#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "segment.h"

/* Calcule le CRC-32 d'un tampon d'octets. */
uint32_t calculer_crc(const uint8_t *data, size_t len);

/* Calcule et stocke le CRC d'un segment de données. */
void data_set_crc(data_t *seg);

/* Vérifie l'intégrité d'un segment de données. */
bool data_check_crc(const data_t *seg);
