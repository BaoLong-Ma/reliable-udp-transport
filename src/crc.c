#include "crc.h"

#include <string.h>

/*
 * Polynôme générateur CRC-32 :
 * x^32 + x^26 + x^23 + x^22 + x^16 + x^12 + x^11 + x^10 + x^8
 *      + x^7 + x^5 + x^4 + x^2 + x + 1  (0x04C11DB7)
 */
uint32_t calculer_crc(const uint8_t *data, size_t len)
{
    uint32_t crc = 0x00000000;

    for (size_t i = 0; i < len; i++)
    {
        crc ^= ((uint32_t)data[i] << 24);

        for (int j = 0; j < 8; j++)
        {
            if (crc & 0x80000000)
                crc = (crc << 1) ^ 0x04C11DB7;
            else
                crc <<= 1;
        }
    }

    return crc;
}

/* Calcule le CRC sur l'en-tête (hors CRC) et la charge utile du segment. */
static uint32_t crc_segment(const data_t *seg)
{
    uint8_t buf[sizeof(seg->seq_num) + sizeof(seg->longueur) + MAX_PAYLOAD];
    size_t taille = 0;

    memcpy(buf + taille, &seg->seq_num, sizeof(seg->seq_num));
    taille += sizeof(seg->seq_num);
    memcpy(buf + taille, &seg->longueur, sizeof(seg->longueur));
    taille += sizeof(seg->longueur);

    if (seg->longueur > 0)
    {
        memcpy(buf + taille, seg->payload, (size_t)seg->longueur);
        taille += (size_t)seg->longueur;
    }

    return calculer_crc(buf, taille);
}

void data_set_crc(data_t *seg)
{
    seg->crc = crc_segment(seg);
}

bool data_check_crc(const data_t *seg)
{
    return seg->crc == crc_segment(seg);
}
