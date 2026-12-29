#pragma once

#include <stdint.h>

#define MAX_PAYLOAD 1024 /* Données utiles par segment (octets). */
#define WNDSIZE 1024     /* Taille de la fenêtre glissante (segments). */
#define MAX_BUFF 1024    /* Taille du tampon circulaire d'envoi/réception. */
#define SACK_BYTES (WNDSIZE / 8)

/* Segment de données émetteur -> récepteur. */
typedef struct
{
    uint32_t seq_num;
    int longueur;
    char payload[MAX_PAYLOAD];
    uint32_t crc;
} data_t;

/* Acquittement récepteur -> émetteur. */
typedef struct
{
    uint32_t ack_num;
    uint8_t sack_bitmap[SACK_BYTES];
} ack_t;
