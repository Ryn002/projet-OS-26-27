#include "communication.h"
#include <errno.h>
#include <unistd.h>

bool lire_complet(int fd, void *buffer, size_t taille)
{
    char *suite = buffer;
    while (taille > 0) {
        ssize_t lus = read(fd, suite, taille);
        if (lus < 0 && errno == EINTR) continue;
        if (lus <= 0) {
            if (lus == 0) errno = EPIPE;
            return false;
        }
        suite += lus;
        taille -= (size_t)lus;
    }
    return true;
}

bool ecrire_complet(int fd, const void *buffer, size_t taille)
{
    const char *suite = buffer;
    while (taille > 0) {
        ssize_t ecrits = write(fd, suite, taille);
        if (ecrits < 0 && errno == EINTR) continue;
        if (ecrits <= 0) {
            if (ecrits == 0) errno = EPIPE;
            return false;
        }
        suite += ecrits;
        taille -= (size_t)ecrits;
    }
    return true;
}
