#ifndef COMMUNICATION_H
#define COMMUNICATION_H

#include <stdbool.h>
#include <stddef.h>

/* read/write peuvent transférer moins d'octets que demandé. */
bool lire_complet(int fd, void *buffer, size_t taille);
bool ecrire_complet(int fd, const void *buffer, size_t taille);

#endif
