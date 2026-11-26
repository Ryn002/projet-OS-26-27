#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>

#include "utils.h"


#define _POSIX_C_SOURCE 200809L



void putfront(ligne){
    FILE *recette = fopen(ligne, "r");
    if (recette == NULL) {
        perror(ligne);
        continue;
    }

    char *ligne_csv = NULL;
    size_t capacite_csv = 0;

    while (getline(&ligne_csv, &capacite_csv, recette) != -1) {
        fputs(ligne_csv, stdout);
    }

    free(ligne_csv);
    fclose(recette);
}


int main(void)
{
    char *ligne = NULL;
    size_t capacite = 0;
    ssize_t longueur;

    while ((longueur = getline(&ligne, &capacite, stdin)) != -1) {
        if (longueur > 0 && ligne[longueur - 1] == '\n') {
            ligne[longueur - 1] = '\0';
        }

        putfront(ligne);
    }

    free(ligne);
    return 0;
}
