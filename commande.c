#define _POSIX_C_SOURCE 200112L
#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void verifier(ssize_t resultat, const char *operation)
{
    if (resultat < 0) {
        perror(operation);
        exit(EXIT_FAILURE);
    }
}

static int entier_positif(const char *texte)
{
    char *fin;
    errno = 0;
    long valeur = strtol(texte, &fin, 10);
    if (errno == ERANGE || *fin != '\0' || valeur <= 0 || valeur > INT_MAX) {
        return 0;
    }
    return (int)valeur;
}

static int preparer_requete(int argc, char *argv[], char *requete, size_t taille)
{
    if (argc == 2 && strcmp(argv[1], "menu") == 0) {
        return snprintf(requete, taille, "GET menu\n");
    }

    if ((argc == 3 || argc == 4) && strcmp(argv[1], "plat") == 0) {
        int id = entier_positif(argv[2]);
        int quantite = argc == 4 ? entier_positif(argv[3]) : 1;
        if (id > 0 && quantite > 0) {
            if (argc == 3) {
                return snprintf(requete, taille, "GET plat %d\n", id);
            }
            return snprintf(requete, taille, "GET plat %d %d\n", id, quantite);
        }
    }

    fprintf(stderr, "Usage : %s menu | plat <id> [quantite]\n", argv[0]);
    return -1;
}

static void ecrire_tout(int fd, const char *texte, size_t longueur)
{
    while (longueur > 0) {
        ssize_t ecrits = write(fd, texte, longueur);
        if (ecrits < 0 && errno == EINTR) {
            continue;
        }
        verifier(ecrits, "write");
        if (ecrits == 0) {
            fprintf(stderr, "Écriture interrompue.\n");
            exit(EXIT_FAILURE);
        }
        texte += ecrits;
        longueur -= (size_t)ecrits;
    }
}

int main(int argc, char *argv[])
{
    char requete[128];
    int longueur = preparer_requete(argc, argv, requete, sizeof(requete));
    if (longueur < 0 || (size_t)longueur >= sizeof(requete)) {
        return EXIT_FAILURE;
    }

    signal(SIGPIPE, SIG_IGN);

    const char *ip = getenv("IP_CUISINE");
    if (ip == NULL) {
        ip = "127.0.0.1";
    }
    struct sockaddr_in serveur = {0};
    serveur.sin_family = AF_INET;
    serveur.sin_port = htons(3333);
    if (inet_pton(AF_INET, ip, &serveur.sin_addr) != 1) {
        fprintf(stderr, "Adresse IP invalide : %s\n", ip);
        return EXIT_FAILURE;
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    verifier(sock, "socket");
    verifier(connect(sock, (struct sockaddr *)&serveur, sizeof(serveur)), "connect");

    ecrire_tout(sock, requete, (size_t)longueur);
    /* signale la fin de la requête et laisse la socket ouverte en lecture */
    shutdown(sock, SHUT_WR);

    char buffer[1024];
    ssize_t lus;
    int reponse_recue = 0;
    /* tcp peut livrer la réponse en plusieurs lectures */
    while ((lus = read(sock, buffer, sizeof(buffer))) != 0) {
        if (lus < 0 && errno == EINTR) {
            continue;
        }
        verifier(lus, "read");
        ecrire_tout(STDOUT_FILENO, buffer, (size_t)lus);
        reponse_recue = 1;
    }
    close(sock);

    if (!reponse_recue) {
        fprintf(stderr, "Aucune réponse reçue.\n");
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
