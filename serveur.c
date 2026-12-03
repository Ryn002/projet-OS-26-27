#define _POSIX_C_SOURCE 200809L
#include "serveur.h"
#include "communication.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

typedef struct Client Client;

typedef struct {
    Cuisine *cuisine;
    pthread_mutex_t mutex;
    pthread_cond_t client_ferme;
    Client *clients;
} Serveur;

struct Client {
    int socket;
    Serveur *serveur;
    Client *suivant;
};

static int entier_positif(const char *texte)
{
    if (texte == NULL) {
        return 0;
    }
    char *fin;
    errno = 0;
    long nombre = strtol(texte, &fin, 10);
    if (errno == ERANGE || *fin != '\0' || nombre <= 0 || nombre > INT_MAX) {
        return 0;
    }
    return (int)nombre;
}

/* comme dans le tp 6 plusieurs appels à read peuvent être nécessaires sur une socket tcp */
static bool lire_requete(int socket, char *requete, size_t capacite)
{
    size_t longueur = 0;
    bool valide = true;
    for (;;) {
        char caractere;
        ssize_t lu = read(socket, &caractere, 1);
        if (lu < 0 && errno == EINTR) {
            continue;
        }
        if (lu < 0) {
            return false;
        }
        if (lu == 0 || caractere == '\n') {
            requete[longueur] = '\0';
            return valide && longueur > 0;
        }
        /* Consommer la ligne invalide avant KO évite un reset TCP à la fermeture. */
        if (caractere == '\0' || longueur == capacite - 1) {
            valide = false;
        } else {
            requete[longueur++] = caractere;
        }
    }
}

static void repondre(int socket, Cuisine *cuisine)
{
    char requete[128];
    if (!lire_requete(socket, requete, sizeof(requete))) {
        ecrire_complet(socket, "KO\n", 3);
        return;
    }

    char *suite = NULL;
    const char *separateurs = " \t\r";
    char *verbe = strtok_r(requete, separateurs, &suite);
    char *action = verbe == NULL ? NULL : strtok_r(NULL, separateurs, &suite);
    char *argument = action == NULL ? NULL : strtok_r(NULL, separateurs, &suite);
    if (verbe != NULL && strcmp(verbe, "GET") == 0 && action != NULL) {
        if (strcmp(action, "menu") == 0 && argument == NULL) {
            char *menu = cuisine_menu(cuisine);
            if (menu != NULL) {
                if (ecrire_complet(socket, "OK \"", 4) &&
                    ecrire_complet(socket, menu, strlen(menu))) {
                    ecrire_complet(socket, "\"\n", 2);
                }
                free(menu);
                return;
            }
        } else if (strcmp(action, "plat") == 0 && argument != NULL) {
            char *quantite_texte = strtok_r(NULL, separateurs, &suite);
            int id = entier_positif(argument);
            int quantite = quantite_texte == NULL ? 1 : entier_positif(quantite_texte);
            if (id > 0 && quantite > 0 && strtok_r(NULL, separateurs, &suite) == NULL) {
                ResultatCommande resultat = cuisine_commander(cuisine, id, quantite);
                if (resultat == COMMANDE_OK) {
                    char reponse[64];
                    int taille = snprintf(reponse, sizeof(reponse), "OK %d %d\n", id, quantite);
                    ecrire_complet(socket, reponse, (size_t)taille);
                    return;
                }
                if (resultat == COMMANDE_EPUISEE) {
                    char reponse[64];
                    int taille = snprintf(reponse, sizeof(reponse), "EPUISE %d\n", id);
                    ecrire_complet(socket, reponse, (size_t)taille);
                    return;
                }
            }
        }
    }
    ecrire_complet(socket, "KO\n", 3);
}

static void *traiter_client(void *argument)
{
    Client *client = argument;
    Serveur *serveur = client->serveur;
    repondre(client->socket, serveur->cuisine);

    /* la fermeture indique au client la fin de la réponse */
    pthread_mutex_lock(&serveur->mutex);
    Client **position = &serveur->clients;
    while (*position != client) {
        position = &(*position)->suivant;
    }
    *position = client->suivant;
    close(client->socket);
    free(client);
    pthread_cond_signal(&serveur->client_ferme);
    pthread_mutex_unlock(&serveur->mutex);
    return NULL;
}

static void lancer_client(Serveur *serveur, int socket)
{
    Client *client = malloc(sizeof(*client));
    if (client == NULL) {
        close(socket);
        return;
    }

    pthread_mutex_lock(&serveur->mutex);
    *client = (Client){socket, serveur, serveur->clients};
    serveur->clients = client;
    pthread_t thread;
    int erreur = pthread_create(&thread, NULL, traiter_client, client);
    if (erreur != 0) {
        fprintf(stderr, "pthread_create: %s\n", strerror(erreur));
        serveur->clients = client->suivant;
        close(socket);
        free(client);
    } else {
        pthread_detach(thread);
    }
    pthread_mutex_unlock(&serveur->mutex);
}

int lancer_serveur(Cuisine *cuisine, int fd_signaux)
{
    /* les appels à socket bind listen et accept suivent le serveur écho du tp 6 */
    int ecoute = socket(AF_INET, SOCK_STREAM, 0);
    if (ecoute < 0) {
        perror("socket");
        return -1;
    }

    int option = 1;
    struct sockaddr_in adresse = {0};
    adresse.sin_family = AF_INET;
    adresse.sin_port = htons(3333);
    inet_pton(AF_INET, "127.0.0.1", &adresse.sin_addr);
    /* une connexion peut disparaître entre poll et accept */
    if (fcntl(ecoute, F_SETFL, O_NONBLOCK) < 0 ||
        setsockopt(ecoute, SOL_SOCKET, SO_REUSEADDR, &option, sizeof(option)) < 0 ||
        bind(ecoute, (struct sockaddr *)&adresse, sizeof(adresse)) < 0 ||
        listen(ecoute, SOMAXCONN) < 0) {
        perror("écoute du serveur");
        close(ecoute);
        return -1;
    }

    Serveur serveur = {
        .cuisine = cuisine,
        .mutex = PTHREAD_MUTEX_INITIALIZER,
        .client_ferme = PTHREAD_COND_INITIALIZER
    };
    struct pollfd attente[] = {{ecoute, POLLIN, 0}, {fd_signaux, POLLIN, 0}};
    int resultat = 0;
    for (;;) {
        if (poll(attente, 2, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll");
            resultat = -1;
            break;
        }
        if (attente[1].revents != 0 && cuisine_traiter_signaux(cuisine, fd_signaux)) {
            break;
        }
        if (attente[0].revents == 0) {
            continue;
        }
        int client = accept(ecoute, NULL, NULL);
        if (client < 0) {
            if (errno == EINTR || errno == ECONNABORTED || errno == EAGAIN || errno == EWOULDBLOCK) {
                continue;
            }
            perror("accept");
            resultat = -1;
            break;
        }
        if (fcntl(client, F_SETFL, 0) < 0) {
            perror("fcntl client");
            close(client);
            continue;
        }
        lancer_client(&serveur, client);
    }

    close(ecoute);
    /* réveille les clients en attente et laisse leurs threads libérer les sockets */
    pthread_mutex_lock(&serveur.mutex);
    for (Client *client = serveur.clients; client != NULL; client = client->suivant) {
        shutdown(client->socket, SHUT_RDWR);
    }
    while (serveur.clients != NULL) {
        pthread_cond_wait(&serveur.client_ferme, &serveur.mutex);
    }
    pthread_mutex_unlock(&serveur.mutex);
    pthread_cond_destroy(&serveur.client_ferme);
    pthread_mutex_destroy(&serveur.mutex);
    return resultat;
}
