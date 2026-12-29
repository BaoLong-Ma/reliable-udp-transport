#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdnoreturn.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "segment.h"

#define CHK(op)     \
  do                \
  {                 \
    if ((op) == -1) \
    {               \
      perror(#op);  \
      exit(1);      \
    }               \
  } while (0)

#define CHKA(op)                                         \
  do                                                     \
  {                                                      \
    int error = 0;                                       \
    if ((error = (op)) != 0)                             \
    {                                                    \
      fprintf(stderr, #op " %s\n", gai_strerror(error)); \
      exit(EXIT_FAILURE);                                \
    }                                                    \
  } while (0)

#define BUFSIZE 2048

noreturn void usage(const char *prog)
{
  fprintf(stderr,
          "usage: %s port_send port_recv ip_emetteur port_emetteur "
          "ip_recepteur port_recepteur tx_perte nb_corruptions\n"
          "  port_send      : port local côté émetteur\n"
          "  port_recv      : port local côté récepteur\n"
          "  tx_perte       : taux de perte des paquets [0.0, 1.0]\n"
          "  nb_corruptions : nombre d'inversions de bits par paquet corrompu\n",
          prog);
  exit(EXIT_FAILURE);
}

/* Corrompt aléatoirement des bits dans la charge utile du paquet. */
static void corrompre(int nb_corruptions, char *buffer, ssize_t n)
{
  ssize_t payload_start = (ssize_t)offsetof(data_t, payload);
  if (n <= payload_start)
    return;

  for (int i = 0; i < nb_corruptions; i++)
  {
    size_t byte_index = (size_t)payload_start +
                        (size_t)(rand() % (size_t)(n - payload_start));
    int bit_index = rand() % 8;
    buffer[byte_index] ^= (char)(1 << bit_index);
  }
}

/* Transmet le paquet avec une probabilité (1 - tx_perte). */
static int transmettre(double tx_perte, int sockfd, const char *buffer, ssize_t n)
{
  if ((double)rand() / RAND_MAX >= tx_perte)
  {
    CHK(send(sockfd, buffer, (size_t)n, 0));
    return 1;
  }
  return 0;
}

void main_loop(double tx_perte, int nb_corruptions, int sock_send, int sock_recv)
{
  struct pollfd pfds[2];
  pfds[0].fd = sock_send;
  pfds[0].events = POLLIN;
  pfds[1].fd = sock_recv;
  pfds[1].events = POLLIN;

  ssize_t n;
  char buffer[BUFSIZE];

  while (1)
  {
    CHK(poll(pfds, 2, -1));

    /* Paquets de l'émetteur vers le récepteur. */
    if (pfds[0].revents & POLLIN)
    {
      CHK(n = recv(sock_send, buffer, BUFSIZE, 0));
      if (n > 0)
      {
        uint32_t seq_disp;
        memcpy(&seq_disp, buffer, sizeof seq_disp);
        printf("E->R, seq=%u -> ", ntohl(seq_disp));

        if (nb_corruptions > 0 && n > 1 && ((double)rand() / RAND_MAX < 0.1))
        {
          corrompre(nb_corruptions, buffer, n);
          printf("%d inversion(s), ", nb_corruptions);
        }

        if (transmettre(tx_perte, sock_recv, buffer, n))
          printf("transmis\n");
        else
          printf("perdu\n");

        fflush(stdout);

        /* Un segment de longueur nulle annonce la fin de la transmission. */
        if (n == (ssize_t)offsetof(data_t, payload))
          return;
      }
    }

    /* Acquittements du récepteur vers l'émetteur. */
    if (pfds[1].revents & POLLIN)
    {
      CHK(n = recv(sock_recv, buffer, BUFSIZE, 0));
      if (n > 0)
      {
        uint32_t ack_disp;
        memcpy(&ack_disp, buffer, sizeof ack_disp);
        printf("R->E, ack=%u -> ", ntohl(ack_disp));

        if (transmettre(tx_perte, sock_send, buffer, n))
          printf("transmis\n");
        else
          printf("perdu\n");

        fflush(stdout);
      }
    }
  }
}

static int socket_factory(char *local_port, char *ip, char *port)
{
  int sockfd;

  if (local_port != NULL)
  {
    struct addrinfo *local, hints = {0};
    hints.ai_family = AF_INET6;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_PASSIVE | AI_NUMERICSERV;
    CHKA(getaddrinfo(NULL, local_port, &hints, &local));

    int value = 0;
    CHK(sockfd = socket(local->ai_family, local->ai_socktype,
                        local->ai_protocol));
    CHK(setsockopt(sockfd, IPPROTO_IPV6, IPV6_V6ONLY, &value, sizeof value));
    CHK(bind(sockfd, local->ai_addr, local->ai_addrlen));
    freeaddrinfo(local);
  }

  struct addrinfo *dest, hints2 = {0};
  hints2.ai_family = AF_UNSPEC;
  hints2.ai_socktype = SOCK_DGRAM;
  hints2.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
  CHKA(getaddrinfo(ip, port, &hints2, &dest));

  if (local_port == NULL)
    CHK(sockfd = socket(dest->ai_family, dest->ai_socktype, dest->ai_protocol));

  CHK(connect(sockfd, dest->ai_addr, dest->ai_addrlen));
  freeaddrinfo(dest);

  return sockfd;
}

void quit(int signo)
{
  (void)signo;
  exit(EXIT_SUCCESS);
}

int main(int argc, char *argv[])
{
  if (argc != 9)
    usage(argv[0]);

  srand((unsigned int)time(NULL));

  struct sigaction sa;
  sa.sa_handler = quit;
  sa.sa_flags = 0;
  CHK(sigemptyset(&sa.sa_mask));
  CHK(sigaction(SIGTERM, &sa, NULL));

  double tx_perte;
  if (sscanf(argv[7], "%lf", &tx_perte) != 1 || tx_perte < 0.0 || tx_perte > 1.0)
  {
    fprintf(stderr, "erreur : tx_perte doit être dans [0.0, 1.0]\n");
    exit(EXIT_FAILURE);
  }

  int nb_corruptions;
  if (sscanf(argv[8], "%d", &nb_corruptions) != 1 || nb_corruptions < 0)
  {
    fprintf(stderr, "erreur : nb_corruptions doit être un entier >= 0\n");
    exit(EXIT_FAILURE);
  }

  int sock_send = socket_factory(argv[1], argv[3], argv[4]);
  int sock_recv = socket_factory(argv[2], argv[5], argv[6]);

  printf("medium démarré : tx_perte=%.2f nb_corruptions=%d\n",
         tx_perte, nb_corruptions);
  fflush(stdout);

  main_loop(tx_perte, nb_corruptions, sock_send, sock_recv);

  CHK(close(sock_send));
  CHK(close(sock_recv));
  return 0;
}
