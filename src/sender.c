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

/* Envoie un segment de données avec son CRC et les champs en boutisme réseau. */
static void send_data(int fd, const data_t *seg)
{
    data_t seg_r = *seg;

    data_set_crc(&seg_r);
    seg_r.seq_num = htonl(seg_r.seq_num);
    seg_r.longueur = htonl((uint32_t)seg_r.longueur);
    seg_r.crc = htonl(seg_r.crc);

    CHK(send(fd, &seg_r, sizeof(data_t), 0));
}

/* Met à jour la base de la fenêtre et la table SACK à partir d'un ACK. */
static void on_ack(const ack_t *ack, uint32_t *base, uint32_t next_seq,
                   int *paquet_sack)
{
    uint32_t ack_recu = ntohl(ack->ack_num);

    if (ack_recu > *base && ack_recu <= next_seq)
    {
        for (uint32_t i = *base; i < ack_recu; i++)
            paquet_sack[i % MAX_BUFF] = 0;

        *base = ack_recu;
    }

    for (int i = 0; i < WNDSIZE; i++)
    {
        int byte = i / 8;
        int bit = i % 8;

        if (ack->sack_bitmap[byte] & (1 << bit))
        {
            int index = (int)ack_recu + i;
            if (index < (int)next_seq)
                paquet_sack[index % MAX_BUFF] = 1;
        }
    }
}

/* Retransmet sélectivement les paquets non acquittés après un timeout. */
static void on_timeout(int fd, uint32_t base, uint32_t next_seq,
                       data_t *fenetre_tampon, const int *paquet_sack)
{
    printf("Timeout expiré, retransmission sélective des paquets.\n");

    for (uint32_t i = base; i < next_seq; i++)
    {
        int index = i % MAX_BUFF;
        if (paquet_sack[index] == 0)
            send_data(fd, &fenetre_tampon[index]);
    }
}

/* Lit le fichier et envoie des segments tant que la fenêtre n'est pas pleine. */
static void remplir_et_envoyer(int fd, FILE *fp, uint32_t base,
                               uint32_t *next_seq, data_t *fenetre_tampon,
                               int *fin_transmission)
{
    while ((*next_seq - base) < WNDSIZE && !(*fin_transmission))
    {
        data_t paq = {0};
        paq.seq_num = *next_seq;

        size_t n_read = fread(paq.payload, 1, MAX_PAYLOAD, fp);
        if (n_read == 0)
        {
            if (ferror(fp))
            {
                perror("fread");
                exit(1);
            }
            *fin_transmission = 1;
            break;
        }

        paq.longueur = (int)n_read;
        int index = *next_seq % MAX_BUFF;
        fenetre_tampon[index] = paq;

        send_data(fd, &paq);
        (*next_seq)++;
    }
}

noreturn static void usage(const char *p)
{
    fprintf(stderr, "usage: %s port_local ip_medium port_medium fichier\n", p);
    exit(1);
}

int main(int argc, char *argv[])
{
    if (argc != 5)
        usage(argv[0]);

    int fd = socket_init(argv[1], argv[2], argv[3]);

    FILE *fp = fopen(argv[4], "rb");
    if (!fp)
    {
        perror("fopen");
        exit(1);
    }

    struct pollfd pfd = {.fd = fd, .events = POLLIN};

    uint32_t next_seq = 0;
    uint32_t base = 0;
    data_t fenetre_tampon[MAX_BUFF];
    int paquet_sack[MAX_BUFF] = {0};
    int fin_transmission = 0;

    remplir_et_envoyer(fd, fp, base, &next_seq, fenetre_tampon, &fin_transmission);

    while (1)
    {
        if (fin_transmission && base == next_seq)
            break;

        int res = poll(&pfd, 1, 2000);
        if (res == 0)
        {
            on_timeout(fd, base, next_seq, fenetre_tampon, paquet_sack);
        }
        else if (res < 0)
        {
            perror("poll");
            exit(1);
        }

        if (pfd.revents & POLLIN)
        {
            ack_t ack_recu = {0};
            CHK(recv(fd, &ack_recu, sizeof ack_recu, 0));
            on_ack(&ack_recu, &base, next_seq, paquet_sack);
        }

        remplir_et_envoyer(fd, fp, base, &next_seq, fenetre_tampon, &fin_transmission);
    }

    /* Segment de fin : longueur nulle et numéro de séquence suivant. */
    data_t fin = {0};
    fin.seq_num = next_seq;
    fin.longueur = 0;
    send_data(fd, &fin);

    fclose(fp);
    CHK(close(fd));
    return 0;
}
