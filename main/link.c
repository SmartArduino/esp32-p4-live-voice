#include "link.h"

#include "mbedtls/ecdh.h"
#include "mbedtls/ecp.h"
#include "mbedtls/gcm.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha256.h"

#include <stdlib.h>
#include <string.h>

enum {
    MSG_HELLO = 0x01,       // page  → board: version, public key
    MSG_KEY = 0x02,         // board → page:  version, public key, commitment
    MSG_NONCE = 0x03,       // page  → board: nonce
    MSG_REVEAL = 0x04,      // board → page:  nonce
    MSG_SEALED = 0x10,      // both ways: counter, ciphertext, tag

    FRAME_FIRST = 0x80,
    FRAME_LAST = 0x40,
    FRAME_SEQUENCE = 0x3F,

    POINT = 65,             // uncompressed P-256 point
    NONCE = 16,
    HASH = 32,
    TAG = 16,
    SEALED_HEAD = 5,        // type and 32-bit counter, also authenticated
};

typedef enum { WAIT_HELLO, WAIT_NONCE, WAIT_OWNER, READY, BROKEN } state_t;

struct link {
    link_io_t io;
    state_t state;
    size_t frame;

    uint8_t page_key[POINT], board_key[POINT];
    uint8_t board_nonce[NONCE];
    uint8_t shared[HASH];
    mbedtls_gcm_context receive_key, send_key;
    uint32_t received, sent;

    uint8_t buffer[LINK_MESSAGE_MAX + 1];
    size_t length;
    uint8_t sequence;
    bool collecting;
    uint8_t out[LINK_MESSAGE_MAX];
    uint8_t out_sequence;
};

static int random_bytes(void *context, unsigned char *out, size_t length)
{
    link_t *l = context;
    l->io.random(l->io.context, out, length);
    return 0;
}

// SHA-256 over a label and up to four parts, all of fixed length.
static void hash(uint8_t out[HASH], const char *label, const uint8_t *a, size_t a_length, const uint8_t *b,
                 size_t b_length, const uint8_t *c, size_t c_length, const uint8_t *d, size_t d_length)
{
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts(&ctx, 0);
    mbedtls_sha256_update(&ctx, (const uint8_t *)label, strlen(label));
    if (a) mbedtls_sha256_update(&ctx, a, a_length);
    if (b) mbedtls_sha256_update(&ctx, b, b_length);
    if (c) mbedtls_sha256_update(&ctx, c, c_length);
    if (d) mbedtls_sha256_update(&ctx, d, d_length);
    mbedtls_sha256_finish(&ctx, out);
    mbedtls_sha256_free(&ctx);
}

static bool transmit(link_t *l, const uint8_t *message, size_t length)
{
    uint8_t packet[512];
    size_t room = l->frame - 1, at = 0;
    do {
        size_t part = length - at > room ? room : length - at;
        packet[0] = (at == 0 ? FRAME_FIRST : 0) | (at + part == length ? FRAME_LAST : 0) |
                    (l->out_sequence++ & FRAME_SEQUENCE);
        memcpy(packet + 1, message + at, part);
        if (!l->io.send(l->io.context, packet, part + 1)) return false;
        at += part;
    } while (at < length);
    return true;
}

// Our key pair and the shared secret. The private key lives only in here.
static bool agree(link_t *l)
{
    mbedtls_ecp_group group;
    mbedtls_mpi secret, z;
    mbedtls_ecp_point own, peer;
    size_t written = 0;
    mbedtls_ecp_group_init(&group);
    mbedtls_mpi_init(&secret);
    mbedtls_mpi_init(&z);
    mbedtls_ecp_point_init(&own);
    mbedtls_ecp_point_init(&peer);
    bool ok = !mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) &&
              !mbedtls_ecp_point_read_binary(&group, &peer, l->page_key, POINT) &&
              !mbedtls_ecp_check_pubkey(&group, &peer) &&
              !mbedtls_ecdh_gen_public(&group, &secret, &own, random_bytes, l) &&
              !mbedtls_ecp_point_write_binary(&group, &own, MBEDTLS_ECP_PF_UNCOMPRESSED, &written, l->board_key,
                                              POINT) &&
              written == POINT && !mbedtls_ecdh_compute_shared(&group, &z, &peer, &secret, random_bytes, l) &&
              !mbedtls_mpi_write_binary(&z, l->shared, HASH);
    mbedtls_ecp_point_free(&peer);
    mbedtls_ecp_point_free(&own);
    mbedtls_mpi_free(&z);
    mbedtls_mpi_free(&secret);
    mbedtls_ecp_group_free(&group);
    return ok;
}

static bool on_hello(link_t *l, const uint8_t *body, size_t length)
{
    if (length != 1 + POINT || body[0] != LINK_VERSION) return false;
    memcpy(l->page_key, body + 1, POINT);
    if (!agree(l)) return false;
    l->io.random(l->io.context, l->board_nonce, NONCE);

    // The commitment fixes our nonce before the page reveals its own, so the
    // six-digit number cannot be searched for from either side.
    uint8_t reply[2 + POINT + HASH] = {MSG_KEY, LINK_VERSION};
    memcpy(reply + 2, l->board_key, POINT);
    hash(reply + 2 + POINT, "p4live/1 commit", l->board_key, POINT, l->page_key, POINT, l->board_nonce, NONCE, NULL, 0);
    l->state = WAIT_NONCE;
    return transmit(l, reply, sizeof(reply));
}

static bool on_nonce(link_t *l, const uint8_t *body, size_t length)
{
    if (length != NONCE) return false;
    uint8_t transcript[HASH], digest[HASH], keys[64];
    hash(transcript, "p4live/1", l->page_key, POINT, l->board_key, POINT, body, NONCE, l->board_nonce, NONCE);
    hash(digest, "p4live/1 code", transcript, HASH, NULL, 0, NULL, 0, NULL, 0);

    static const char info[] = "p4live/1 keys";
    bool ok = !mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), transcript, HASH, l->shared, HASH,
                            (const uint8_t *)info, sizeof(info) - 1, keys, sizeof(keys)) &&
              !mbedtls_gcm_setkey(&l->receive_key, MBEDTLS_CIPHER_ID_AES, keys, 256) &&
              !mbedtls_gcm_setkey(&l->send_key, MBEDTLS_CIPHER_ID_AES, keys + 32, 256);
    mbedtls_platform_zeroize(keys, sizeof(keys));
    mbedtls_platform_zeroize(l->shared, sizeof(l->shared));
    if (!ok) return false;

    uint8_t reply[1 + NONCE] = {MSG_REVEAL};
    memcpy(reply + 1, l->board_nonce, NONCE);
    if (!transmit(l, reply, sizeof(reply))) return false;
    l->state = WAIT_OWNER;
    uint32_t number = (uint32_t)digest[0] << 24 | (uint32_t)digest[1] << 16 | (uint32_t)digest[2] << 8 | digest[3];
    l->io.code(l->io.context, number % 1000000);
    return true;
}

// Each direction has its own key, so the counter alone makes the IV unique.
static void make_iv(uint8_t iv[12], const uint8_t head[SEALED_HEAD])
{
    memset(iv, 0, 12);
    memcpy(iv + 8, head + 1, 4);
}

static bool on_sealed(link_t *l, uint8_t *message, size_t length)
{
    if (length < SEALED_HEAD + TAG) return false;
    uint32_t counter = (uint32_t)message[1] << 24 | (uint32_t)message[2] << 16 | (uint32_t)message[3] << 8 | message[4];
    if (counter != l->received) return false;       // lost, repeated or reordered
    uint8_t iv[12];
    make_iv(iv, message);
    size_t text = length - SEALED_HEAD - TAG;
    uint8_t *body = message + SEALED_HEAD;
    if (mbedtls_gcm_auth_decrypt(&l->receive_key, text, iv, sizeof(iv), message, SEALED_HEAD, body + text, TAG, body,
                                 body)) return false;
    l->received++;
    body[text] = '\0';
    l->io.message(l->io.context, (const char *)body, text);
    mbedtls_platform_zeroize(body, text);           // may have held the key
    return true;
}

static bool dispatch(link_t *l, uint8_t *message, size_t length)
{
    if (!length) return false;
    switch (message[0]) {
    case MSG_HELLO:
        return l->state == WAIT_HELLO && on_hello(l, message + 1, length - 1);
    case MSG_NONCE:
        return l->state == WAIT_NONCE && on_nonce(l, message + 1, length - 1);
    case MSG_SEALED:
        return l->state == READY && on_sealed(l, message, length);
    default:
        return false;
    }
}

link_t *link_create(const link_io_t *io)
{
    link_t *l = calloc(1, sizeof(*l));
    if (!l) return NULL;
    l->io = *io;
    mbedtls_gcm_init(&l->receive_key);
    mbedtls_gcm_init(&l->send_key);
    link_reset(l);
    return l;
}

void link_destroy(link_t *l)
{
    if (!l) return;
    link_reset(l);
    free(l);
}

void link_reset(link_t *l)
{
    link_io_t io = l->io;
    mbedtls_gcm_free(&l->receive_key);
    mbedtls_gcm_free(&l->send_key);
    mbedtls_platform_zeroize(l, sizeof(*l));
    l->io = io;
    l->state = WAIT_HELLO;
    l->frame = LINK_FRAME_MIN;
    mbedtls_gcm_init(&l->receive_key);
    mbedtls_gcm_init(&l->send_key);
}

void link_set_frame(link_t *l, size_t size)
{
    l->frame = size < LINK_FRAME_MIN ? LINK_FRAME_MIN : size > 500 ? 500 : size;
}

bool link_receive(link_t *l, const uint8_t *frame, size_t length)
{
    if (l->state == BROKEN || length < 1) return false;
    uint8_t head = frame[0];
    bool first = head & FRAME_FIRST;
    bool ok = first != l->collecting && (head & FRAME_SEQUENCE) == l->sequence;
    if (ok && first) l->length = 0;
    if (ok) ok = length - 1 <= LINK_MESSAGE_MAX - l->length;
    if (ok) {
        memcpy(l->buffer + l->length, frame + 1, length - 1);
        l->length += length - 1;
        l->sequence = (l->sequence + 1) & FRAME_SEQUENCE;
        l->collecting = !(head & FRAME_LAST);
        if (!l->collecting) ok = dispatch(l, l->buffer, l->length);
    }
    if (!ok) l->state = BROKEN;
    return ok;
}

bool link_accept(link_t *l)
{
    if (l->state != WAIT_OWNER) return false;
    l->state = READY;
    return true;
}

bool link_ready(const link_t *l)
{
    return l->state == READY;
}

bool link_send(link_t *l, const char *text)
{
    size_t length = strlen(text);
    if (l->state != READY || length > LINK_MESSAGE_MAX - SEALED_HEAD - TAG) return false;
    uint32_t counter = l->sent++;
    uint8_t *out = l->out, iv[12];
    out[0] = MSG_SEALED;
    out[1] = counter >> 24;
    out[2] = counter >> 16;
    out[3] = counter >> 8;
    out[4] = counter;
    make_iv(iv, out);
    if (mbedtls_gcm_crypt_and_tag(&l->send_key, MBEDTLS_GCM_ENCRYPT, length, iv, sizeof(iv), out, SEALED_HEAD,
                                  (const uint8_t *)text, out + SEALED_HEAD, TAG, out + SEALED_HEAD + length)) return false;
    return transmit(l, out, SEALED_HEAD + length + TAG);
}
