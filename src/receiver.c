#include "segment.h"
#include "crc.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdnoreturn.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CHK(op)          \
    do                   \
    {                    \
        if ((op) == -1)  \
        {                \
            perror(#op); \
            exit(1);     \
        }                \
    } while (0)

#define CHKA(op)                                             \
    do                                                       \
    {                                                        \
        int _e = (op);                                       \
        if (_e)                                              \
        {                                                    \
            fprintf(stderr, #op ": %s\n", gai_strerror(_e)); \
            exit(1);                                         \
        }                                                    \
    } while (0)

/* Crée un socket UDP double pile, lié au port local et connecté au medium. */
static int socket_init(const char *local_port, const char *ip, const char *port)
{
    struct addrinfo hints = {0}, *ai;
    int fd, off = 0;

    hints.ai_family = AF_INET6;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_PASSIVE | AI_NUMERICSERV;
    CHKA(getaddrinfo(NULL, local_port, &hints, &ai));
    CHK(fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol));
    CHK(setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &off, sizeof off));
    CHK(bind(fd, ai->ai_addr, ai->ai_addrlen));
    freeaddrinfo(ai);

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
    CHKA(getaddrinfo(ip, port, &hints, &ai));
    CHK(connect(fd, ai->ai_addr, ai->ai_addrlen));
    freeaddrinfo(ai);

    return fd;
}

/* Envoie un ACK avec la bitmap SACK de la fenêtre de réception. */
static void send_ack(int fd, uint32_t ack_num, const int *rcved_valid)
{
    ack_t ack = {.ack_num = htonl(ack_num)};
    memset(ack.sack_bitmap, 0, SACK_BYTES);

    for (int i = 0; i < WNDSIZE; i++)
    {
        int index = (ack_num + i) % WNDSIZE;
        if (rcved_valid[index] == 1)
        {
            int byte = i / 8;
            int bit = i % 8;
            ack.sack_bitmap[byte] |= (uint8_t)(1 << bit);
        }
    }

    CHK(send(fd, &ack, sizeof ack, 0));
}

/* Traite un segment de données reçu. */
static void on_data(int fd, const data_t *seg, FILE *fp, uint32_t *base_rcv,
                    data_t *rcved_window, int *rcved_valid)
{
    uint32_t seq = ntohl(seg->seq_num);
    int longueur = ntohl(seg->longueur);

    if (longueur < 0 || longueur > MAX_PAYLOAD)
    {
        send_ack(fd, *base_rcv, rcved_valid);
        return;
    }

    data_t seg_h = *seg;
    seg_h.seq_num = seq;
    seg_h.longueur = longueur;
    seg_h.crc = ntohl(seg->crc);

    if (!data_check_crc(&seg_h))
    {
        printf("Segment corrompu (CRC invalide), seq=%u ignoré.\n", seq);
        send_ack(fd, *base_rcv, rcved_valid);
        return;
    }

    /* Paquet hors de la fenêtre de réception : ignoré. */
    if (seq < *base_rcv || seq >= *base_rcv + WNDSIZE)
    {
        send_ack(fd, *base_rcv, rcved_valid);
        return;
    }

    int index = seq % WNDSIZE;
    if (!rcved_valid[index])
    {
        rcved_window[index] = seg_h;
        rcved_valid[index] = 1;
    }

    /* Écriture continue des paquets consécutifs à partir de base_rcv. */
    while (rcved_valid[*base_rcv % WNDSIZE] == 1)
    {
        int i = *base_rcv % WNDSIZE;
        fwrite(rcved_window[i].payload, 1, (size_t)rcved_window[i].longueur, fp);
        rcved_valid[i] = 0;
        (*base_rcv)++;
    }

    send_ack(fd, *base_rcv, rcved_valid);
}

noreturn static void usage(const char *p)
{
    fprintf(stderr, "usage: %s port_local ip_medium port_medium fichier_sortie\n", p);
    exit(1);
}

int main(int argc, char *argv[])
{
    if (argc != 5)
        usage(argv[0]);

    int fd = socket_init(argv[1], argv[2], argv[3]);

    FILE *fp = fopen(argv[4], "wb");
    if (!fp)
    {
        perror("fopen");
        exit(1);
    }

    struct pollfd pfd = {.fd = fd, .events = POLLIN};

    data_t rcved_window[WNDSIZE];
    int rcved_valid[WNDSIZE] = {0};
    uint32_t base_rcv = 0;

    while (1)
    {
        CHK(poll(&pfd, 1, -1));
        if (!(pfd.revents & POLLIN))
            continue;

        data_t seg = {0};
        ssize_t n_read;
        CHK(n_read = recv(fd, &seg, sizeof seg, 0));

        if (n_read < (ssize_t)offsetof(data_t, payload))
            continue;

        if (ntohl(seg.seq_num) == base_rcv && ntohl(seg.longueur) == 0)
            break;

        on_data(fd, &seg, fp, &base_rcv, rcved_window, rcved_valid);
    }

    fclose(fp);
    CHK(close(fd));
    return 0;
}
