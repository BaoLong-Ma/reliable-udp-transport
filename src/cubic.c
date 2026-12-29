#include "segment.h"
#include "crc.h"

#include <arpa/inet.h>
#include <math.h>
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

/* Paramètres standards de CUBIC. */
#define CUBIC_C 0.4    /* Agressivité de la courbe. */
#define CUBIC_BETA 0.7 /* Fenêtre conservée après une perte (70 %). */

/* État du contrôle de congestion CUBIC. */
static double cwnd = 1.0;
static double ssthresh = 64.0;
static double w_max = 0.0;
static double k = 0.0;
static struct timespec epoch_start = {0, 0};
static struct timespec run_start = {0, 0};
static FILE *cubic_csv = NULL;

/* Calcule une différence de temps en secondes. */
static double get_time_diff(struct timespec start, struct timespec now)
{
    return (double)(now.tv_sec - start.tv_sec) +
           (double)(now.tv_nsec - start.tv_nsec) / 1e9;
}

/* Écrit une ligne d'événement dans le CSV de suivi de cwnd. */
static void log_cubic_csv(const char *event, uint32_t base,
                          uint32_t next_seq, uint32_t ack)
{
    if (!cubic_csv)
        return;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double time_s = get_time_diff(run_start, now);

    fprintf(cubic_csv, "%.6f,%s,%.6f,%.6f,%u,%u,%u\n",
            time_s, event, cwnd, ssthresh, base, next_seq, ack);
}

/* Met à jour cwnd lors de la réception d'un ACK. */
static void cubic_on_ack(void)
{
    if (cwnd < ssthresh)
    {
        /* Slow Start : croissance exponentielle. */
        cwnd += 1.0;
    }
    else
    {
        /* Congestion Avoidance : croissance cubique. */
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);

        if (epoch_start.tv_sec == 0)
        {
            epoch_start = now;
            if (w_max > 0.0)
                k = cbrt((w_max * (1.0 - CUBIC_BETA)) / CUBIC_C);
            else
                k = 0;
        }

        double t = get_time_diff(epoch_start, now);
        double target_cwnd = CUBIC_C * pow(t - k, 3.0) + w_max;

        if (target_cwnd > cwnd)
            cwnd += (target_cwnd - cwnd) / cwnd;
    }
}

/* Applique la réduction de fenêtre de CUBIC après une perte. */
static void cubic_on_loss(void)
{
    if (cwnd < w_max)
        w_max = cwnd * (1.0 + CUBIC_BETA) / 2.0;
    else
        w_max = cwnd;

    ssthresh = cwnd * CUBIC_BETA;
    if (ssthresh < 2.0)
        ssthresh = 2.0;

    cwnd = ssthresh;

    epoch_start.tv_sec = 0;
    epoch_start.tv_nsec = 0;
    k = 0.0;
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

/* Met à jour la base de la fenêtre et la table SACK à partir d'un ACK. */
static void on_ack(const ack_t *ack, uint32_t *base, uint32_t next_seq,
                   int *paquet_sack)
{
    uint32_t ack_recu = ntohl(ack->ack_num);

    if (ack_recu > *base && ack_recu <= next_seq)
    {
        cubic_on_ack();

        for (uint32_t i = *base; i < ack_recu; i++)
            paquet_sack[i % MAX_BUFF] = 0;

        *base = ack_recu;
        log_cubic_csv("ack", *base, next_seq, ack_recu);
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

/* Gère un timeout : réduit cwnd et retransmet les paquets manquants. */
static void on_timeout(int fd, uint32_t base, uint32_t next_seq,
                       data_t *fenetre_tampon, const int *paquet_sack)
{
    printf("Timeout expiré, perte détectée.\n");

    cubic_on_loss();
    printf("[CUBIC] Nouvelle fenêtre cwnd=%.2f, ssthresh=%.2f\n",
           cwnd, ssthresh);
    log_cubic_csv("timeout", base, next_seq, base);

    for (uint32_t i = base; i < next_seq; i++)
    {
        int index = i % MAX_BUFF;
        if (paquet_sack[index] == 0)
            send_data(fd, &fenetre_tampon[index]);
    }
}

/* Envoie de nouveaux segments dans la limite de cwnd. */
static void remplir_et_envoyer(int fd, FILE *fp, uint32_t base,
                               uint32_t *next_seq, data_t *fenetre_tampon,
                               int *fin_transmission)
{
    while ((*next_seq - base) < (uint32_t)cwnd &&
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

    clock_gettime(CLOCK_MONOTONIC, &run_start);

    const char *csv_path = getenv("CUBIC_CSV_PATH");
    if (!csv_path || csv_path[0] == '\0')
        csv_path = "results/csv_data/cubic_data.csv";

    cubic_csv = fopen(csv_path, "w");
    if (!cubic_csv)
    {
        perror("fopen(cubic csv)");
        exit(1);
    }
    fprintf(cubic_csv, "time_s,event,cwnd,ssthresh,base,next_seq,ack\n");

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

    remplir_et_envoyer(fd, fp, base, &next_seq, fenetre_tampon,
                       &fin_transmission);
    log_cubic_csv("start", base, next_seq, base);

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

        remplir_et_envoyer(fd, fp, base, &next_seq, fenetre_tampon,
                           &fin_transmission);
    }

    data_t fin = {0};
    fin.seq_num = next_seq;
    fin.longueur = 0;
    send_data(fd, &fin);

    log_cubic_csv("end", base, next_seq, base);

    fclose(fp);
    if (cubic_csv)
    {
        fclose(cubic_csv);
        cubic_csv = NULL;
    }
    CHK(close(fd));
    return 0;
}
