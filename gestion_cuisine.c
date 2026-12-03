#define _POSIX_C_SOURCE 200809L
#include "gestion_cuisine.h"
#include "liste_projet.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define READ 0
#define WRITE 1

/* Les signaux réveillent le serveur par un pipe. Aucun mutex dans le handler. */
#if ATOMIC_INT_LOCK_FREE != 2
#error "Les notifications de signaux nécessitent des atomic_int sans verrou."
#endif
static atomic_int fd_notification = -1;
static atomic_int arret_demande = 0;

static int installer_signal(int numero, void (*handler)(int))
{
    struct sigaction action = {.sa_handler = handler};
    sigemptyset(&action.sa_mask);
    return sigaction(numero, &action, NULL);
}

static void notifier_cuisine(int numero)
{
    int errno_sauve = errno;
    char evenement = numero == SIGUSR1 ? 's' : 'q';
    if (numero != SIGUSR1) {
        arret_demande = 1;
    }
    int fd = fd_notification;
    if (fd >= 0) {
        ssize_t ecrit;
        do {
            ecrit = write(fd, &evenement, 1);
        } while (ecrit < 0 && errno == EINTR);
    }
    errno = errno_sauve;
}

/* le serveur traite sigusr1 hors du gestionnaire de signal pour pouvoir prendre le mutex */
bool cuisine_traiter_signaux(Cuisine *cuisine, int fd_signaux)
{
    char evenements[64];
    ssize_t lus;
    do {
        lus = read(fd_signaux, evenements, sizeof(evenements));
    } while (lus < 0 && errno == EINTR);
    if (lus <= 0 || arret_demande) {
        return true;
    }
    if (memchr(evenements, 's', (size_t)lus) != NULL) {
        pthread_mutex_lock(&cuisine->mutex);
        if (parent_afficher_liste(cuisine->vers_stock, cuisine->du_stock) < 0) {
            fprintf(stderr, "Stock indisponible.\n");
        }
        pthread_mutex_unlock(&cuisine->mutex);
    }
    return false;
}

/* retire les espaces et les caractères de fin de ligne des fichiers csv du dépôt */
char *nettoyer(char *texte)
{
    while (isspace((unsigned char)*texte)) {
        ++texte;
    }
    char *fin = texte + strlen(texte);
    while (fin > texte && isspace((unsigned char)fin[-1])) {
        *--fin = '\0';
    }
    return texte;
}

/* pour les csv sans titre le nom du plat vient du nom du fichier */
char *nom_du_fichier(const char *chemin)
{
    const char *barre = strrchr(chemin, '/');
    const char *nom = barre == NULL ? chemin : barre + 1;
    size_t taille = strlen(nom);
    if (taille > 4 && strcmp(nom + taille - 4, ".csv") == 0) {
        taille -= 4;
    }
    return strndup(nom, taille);
}

/* regroupe les doublons pour vérifier en une fois la quantité totale de chaque ingrédient */
bool recette_ajouter_ingredient(Recette *recette, char *nom, char *texte_quantite)
{
    nom = nettoyer(nom);
    texte_quantite = nettoyer(texte_quantite);
    char *fin;
    errno = 0;
    long quantite = strtol(texte_quantite, &fin, 10);
    if (*nom == '\0' || strlen(nom) >= sizeof(((Ingredient){0}).nom) ||
        errno == ERANGE || *fin != '\0' || quantite <= 0 || quantite > INT_MAX / LOT_STOCK) {
        return false;
    }

    for (size_t i = 0; i < recette->nb_ingredients; ++i) {
        Ingredient *ingredient = &recette->ingredients[i];
        if (strcmp(ingredient->nom, nom) == 0) {
            if (quantite > INT_MAX / LOT_STOCK - ingredient->quantite) {
                return false;
            }
            ingredient->quantite += (int)quantite;
            return true;
        }
    }

    Ingredient *ingredients = realloc(recette->ingredients,
                                      (recette->nb_ingredients + 1) * sizeof(*ingredients));
    if (ingredients == NULL) {
        return false;
    }
    recette->ingredients = ingredients;
    Ingredient *ingredient = &ingredients[recette->nb_ingredients++];
    *ingredient = (Ingredient){.quantite = (int)quantite};
    strcpy(ingredient->nom, nom);
    return true;
}

/* réapprovisionne le stock sous verrou et annule les ajouts précédents en cas de problème */
static bool approvisionner(Cuisine *cuisine, const Recette *recette)
{
    size_t livres = 0;
    for (; livres < recette->nb_ingredients; ++livres) {
        const Ingredient *ingredient = &recette->ingredients[livres];
        if (parent_add_element(cuisine->vers_stock, cuisine->du_stock, ingredient->nom, ingredient->quantite) != 0) {
            while (livres > 0) {
                const Ingredient *livre = &recette->ingredients[--livres];
                parent_get_element(cuisine->vers_stock, cuisine->du_stock, livre->nom, LOT_STOCK * livre->quantite);
            }
            return false;
        }
    }
    return true;
}

/* Publie uniquement une recette entièrement lue et approvisionnée. */
bool cuisine_ajouter_recette(Cuisine *cuisine, Recette *recette)
{
    bool succes = false;
    pthread_mutex_lock(&cuisine->mutex);
    Recette *menu = realloc(cuisine->recettes,
                           (cuisine->nb_recettes + 1) * sizeof(*menu));
    if (menu != NULL) {
        cuisine->recettes = menu;
        if (approvisionner(cuisine, recette)) {
            cuisine->recettes[cuisine->nb_recettes++] = *recette;
            *recette = (Recette){0};
            succes = true;
        }
    }
    pthread_mutex_unlock(&cuisine->mutex);
    return succes;
}

void liberer_recette(Recette *recette)
{
    free(recette->nom);
    free(recette->ingredients);
}

/* Lecture de stdin interruptible, même si une ligne est encore incomplète.
   getline reste utilisé pour les fichiers CSV dans cuisine.c. */
ssize_t lire_chemin(Cuisine *cuisine, char *chemin, size_t capacite)
{
    struct pollfd attente[] = {{STDIN_FILENO, POLLIN, 0}, {cuisine->fd_arret, POLLIN, 0}};
    size_t longueur = 0;
    bool invalide = false;
    for (;;) {
        if (poll(attente, 2, -1) < 0) {
            if (errno == EINTR) continue;
            perror("poll recettes");
            return -1;
        }
        if (attente[1].revents != 0) return -1;
        char caractere;
        ssize_t lu = read(STDIN_FILENO, &caractere, 1);
        if (lu < 0 && errno == EINTR) continue;
        if (lu < 0) {
            perror("lecture recettes");
            return -1;
        }
        if (lu == 0 || caractere == '\n') {
            if (invalide) {
                fprintf(stderr, "Chemin ignoré : trop long ou contenant un octet nul.\n");
                longueur = 0;
            }
            if (longueur > 0 && chemin[longueur - 1] == '\r') --longueur;
            chemin[longueur] = '\0';
            return lu == 0 && longueur == 0 ? -1 : (ssize_t)longueur;
        }
        if (longueur < capacite - 1 && caractere != '\0') {
            chemin[longueur++] = caractere;
        } else {
            invalide = true;
        }
    }
}

/* copie le menu sous verrou pour que le serveur puisse ensuite envoyer le texte sans tenir le verrou */
char *cuisine_menu(Cuisine *cuisine)
{
    char *menu = NULL;
    size_t taille = 0;
    FILE *texte = open_memstream(&menu, &taille);
    if (texte == NULL) {
        return NULL;
    }

    pthread_mutex_lock(&cuisine->mutex);
    bool succes = fputs("Menu", texte) >= 0;
    for (size_t i = 0; succes && i < cuisine->nb_recettes; ++i) {
        succes = fprintf(texte, "\n%zu.%s", i + 1, cuisine->recettes[i].nom) >= 0;
    }
    pthread_mutex_unlock(&cuisine->mutex);
    if (fclose(texte) == EOF || !succes) {
        free(menu);
        return NULL;
    }
    return menu;
}

/* vérifie tous les ingrédients avant le premier retrait et garde le verrou entre les deux étapes */
ResultatCommande cuisine_commander(Cuisine *cuisine, int id, int quantite)
{
    ResultatCommande resultat = COMMANDE_INVALIDE;
    pthread_mutex_lock(&cuisine->mutex);
    if (id <= 0 || quantite <= 0 || (size_t)id > cuisine->nb_recettes) {
        goto terminer;
    }

    const Recette *recette = &cuisine->recettes[id - 1];
    for (size_t i = 0; i < recette->nb_ingredients; ++i) {
        const Ingredient *ingredient = &recette->ingredients[i];
        int disponible = parent_get_quantity(cuisine->vers_stock, cuisine->du_stock, ingredient->nom);
        if (disponible < 0) {
            goto terminer;
        }
        if (quantite > disponible / ingredient->quantite) {
            resultat = COMMANDE_EPUISEE;
            goto terminer;
        }
    }
    for (size_t i = 0; i < recette->nb_ingredients; ++i) {
        const Ingredient *ingredient = &recette->ingredients[i];
        if (parent_get_element(cuisine->vers_stock, cuisine->du_stock, ingredient->nom, quantite * ingredient->quantite) != 1) {
            goto terminer;
        }
    }
    resultat = COMMANDE_OK;

terminer:
    pthread_mutex_unlock(&cuisine->mutex);
    return resultat;
}

/* le parent garde le serveur dans son thread principal comme dans le tp 4 */
int lancer_cuisine(Cuisine *cuisine)
{
    int fd_signaux[2], fd_arret[2];
    if (pipe(fd_signaux) < 0) {
        perror("pipe signaux");
        return -1;
    }
    if (pipe(fd_arret) < 0) {
        perror("pipe arrêt");
        close(fd_signaux[READ]);
        close(fd_signaux[WRITE]);
        return -1;
    }

    /* le gestionnaire de signal peut écrire dans le pipe sans se bloquer si le pipe est plein */
    int resultat = -1;
    bool thread_lance = false;
    pthread_t recettes;
    if (fcntl(fd_signaux[WRITE], F_SETFL, O_NONBLOCK) < 0) {
        perror("fcntl signaux");
        goto nettoyer;
    }
    fd_notification = fd_signaux[WRITE];
    if (installer_signal(SIGINT, notifier_cuisine) < 0 ||
        installer_signal(SIGTERM, notifier_cuisine) < 0 ||
        installer_signal(SIGUSR1, notifier_cuisine) < 0) {
        perror("sigaction cuisine");
        goto nettoyer;
    }

    cuisine->fd_arret = fd_arret[READ];
    int erreur = pthread_create(&recettes, NULL, charger_recettes, cuisine);
    if (erreur != 0) {
        fprintf(stderr, "pthread_create: %s\n", strerror(erreur));
        goto nettoyer;
    }
    thread_lance = true;
    resultat = lancer_serveur(cuisine, fd_signaux[READ]);

nettoyer:
    /* fermer le pipe réveille le thread de recettes même si stdin est encore ouvert */
    close(fd_arret[WRITE]);
    if (thread_lance) {
        pthread_join(recettes, NULL);
    }
    close(fd_arret[READ]);
    fd_notification = -1;
    close(fd_signaux[WRITE]);
    close(fd_signaux[READ]);
    return resultat;
}
