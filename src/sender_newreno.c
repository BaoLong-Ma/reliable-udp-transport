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
#include <time.h>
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

/* État du contrôle de congestion NewReno. */
struct context
{
    float cwnd;           /* Fenêtre de congestion (en segments). */
    float ssthresh;       /* Seuil de passage en congestion avoidance. */
    uint32_t last_ack;    /* Dernier ACK cumulé reçu. */
    int dup_acks;         /* Nombre d'ACK dupliqués consécutifs. */
    uint32_t recover;     /* Fin de la fenêtre au moment de la perte. */
    int in_fast_recovery; /* Indique si le Fast Recovery est actif. */
};

/* Journalise l'évolution de cwnd pour les scripts de tracé. */
static void log_cwnd(const struct context *ctx)
{
    static struct timespec start = {0, 0};
    if (start.tv_sec == 0)
        clock_gettime(CLOCK_MONOTONIC, &start);

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double t = (now.tv_sec - start.tv_sec) +
               (now.tv_nsec - start.tv_nsec) / 1e9;
    printf("PLOT_CWND %.6f %.2f\n", t, ctx->cwnd);
    fflush(stdout);
}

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

/* Traite un ACK reçu et applique les règles de NewReno. */
static void on_ack(int fd, const ack_t *ack, uint32_t *base, uint32_t next_seq,
                   data_t *fenetre_tampon, int *paquet_sack, struct context *ctx)
{
    uint32_t ack_recu = ntohl(ack->ack_num);

    if (ack_recu > ctx->last_ack)
    {
        if (ctx->in_fast_recovery)
        {
            if (ack_recu >= ctx->recover)
            {
                /* ACK complet : sortie du Fast Recovery. */
                ctx->cwnd = ctx->ssthresh;
                ctx->in_fast_recovery = 0;
                ctx->dup_acks = 0;
                printf("ACK complet (%u) : sortie du Fast Recovery, cwnd=%.2f\n",
                       ack_recu, ctx->cwnd);
            }
            else
            {
                /* ACK partiel : retransmission du trou suivant. */
                int index = ack_recu % MAX_BUFF;
                send_data(fd, &fenetre_tampon[index]);

                float diff = (float)(ack_recu - ctx->last_ack);
                if (diff < ctx->cwnd)
                    ctx->cwnd -= diff;
                else
                    ctx->cwnd = 1.0;
                ctx->cwnd += 1.0;
                printf("ACK partiel (%u) : retransmission de %u, cwnd=%.2f\n",
                       ack_recu, ack_recu, ctx->cwnd);
            }
        }
        else
        {
            if (ctx->cwnd < ctx->ssthresh)
                ctx->cwnd += 1.0; /* Slow Start. */
            else
                ctx->cwnd += 1.0 / ctx->cwnd; /* Congestion Avoidance. */
            ctx->dup_acks = 0;
        }

        for (uint32_t i = *base; i < ack_recu; i++)
            paquet_sack[i % MAX_BUFF] = 0;
        *base = ack_recu;
        ctx->last_ack = ack_recu;
    }
    else if (ack_recu == ctx->last_ack)
    {
        ctx->dup_acks++;
        if (ctx->dup_acks == 3)
        {
            /* Trois ACK dupliqués : Fast Retransmit et Fast Recovery. */
            ctx->ssthresh = (ctx->cwnd / 2 > 2) ? ctx->cwnd / 2 : 2;
            ctx->recover = next_seq;

            int index = ack_recu % MAX_BUFF;
            send_data(fd, &fenetre_tampon[index]);

            ctx->cwnd = ctx->ssthresh + 3.0;
            ctx->in_fast_recovery = 1;
            printf("Triple ACK dupliqué (%u) : Fast Retransmit, "
                   "ssthresh=%.2f, cwnd=%.2f\n",
                   ack_recu, ctx->ssthresh, ctx->cwnd);
        }
        else if (ctx->in_fast_recovery)
        {
            ctx->cwnd += 1.0;
        }
    }

    /* Mise à jour de la table SACK. */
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

    log_cwnd(ctx);
}

/* Gère un timeout : réduit la fenêtre et retransmet les paquets manquants. */
static void on_timeout(int fd, uint32_t base, uint32_t next_seq,
                       data_t *fenetre_tampon, const int *paquet_sack,
                       struct context *ctx)
{
    printf("Timeout : ssthresh=%.2f, cwnd=1, base=%u\n", ctx->ssthresh, base);

    ctx->ssthresh = (ctx->cwnd / 2 > 2) ? ctx->cwnd / 2 : 2;
    ctx->cwnd = 1.0;
    ctx->in_fast_recovery = 0;
    ctx->dup_acks = 0;

    for (uint32_t i = base; i < next_seq; i++)
    {
        int index = i % MAX_BUFF;
        if (paquet_sack[index] == 0)
            send_data(fd, &fenetre_tampon[index]);
    }

    log_cwnd(ctx);
}

/* Envoie de nouveaux segments dans la limite de cwnd. */
static void remplir_et_envoyer(int fd, FILE *fp, uint32_t base,
                               uint32_t *next_seq, data_t *fenetre_tampon,
                               int *fin_transmission, struct context *ctx)
{
    while ((*next_seq - base) < (uint32_t)ctx->cwnd &&
           (*next_seq - base) < MAX_BUFF && !(*fin_transmission))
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

    log_cwnd(ctx);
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

    struct context ctx = {
        .cwnd = 1.0,
        .ssthresh = 64.0,
        .last_ack = 0,
        .dup_acks = 0,
        .recover = 0,
        .in_fast_recovery = 0};

    log_cwnd(&ctx);

    struct pollfd pfd = {.fd = fd, .events = POLLIN};
    uint32_t next_seq = 0;
    uint32_t base = 0;
    data_t fenetre_tampon[MAX_BUFF];
    int paquet_sack[MAX_BUFF] = {0};
    int fin_transmission = 0;

    remplir_et_envoyer(fd, fp, base, &next_seq, fenetre_tampon,
                       &fin_transmission, &ctx);

    while (1)
    {
        if (fin_transmission && base == next_seq)
            break;

        int res = poll(&pfd, 1, 2000);
        if (res == 0)
        {
            on_timeout(fd, base, next_seq, fenetre_tampon, paquet_sack, &ctx);
        }
        else if (res < 0)
        {
            perror("poll");
            exit(1);
        }

        if (pfd.revents & POLLIN)
        {
            ack_t ack_recu = {0};
            if (recv(fd, &ack_recu, sizeof ack_recu, 0) == sizeof ack_recu)
                on_ack(fd, &ack_recu, &base, next_seq, fenetre_tampon,
                       paquet_sack, &ctx);
        }

        remplir_et_envoyer(fd, fp, base, &next_seq, fenetre_tampon,
                           &fin_transmission, &ctx);
    }

    data_t fin = {0};
    fin.seq_num = next_seq;
    fin.longueur = 0;
    send_data(fd, &fin);

    fclose(fp);
    CHK(close(fd));
    return 0;
}
