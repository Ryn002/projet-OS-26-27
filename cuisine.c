#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include "liste_projet.h"

/* le serveur et le chargement des recettes fonctionnent en parallèle avec la gestion des signaux */
#include "serveur.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>

#define READ 0
#define WRITE 1
#define LOT_STOCK 100

/* les pipes du tp 5 transportent une opération et son ingrédient à chaque échange */
typedef enum { STOCK_AJOUTER, STOCK_CONSULTER, STOCK_PRENDRE, STOCK_AFFICHER } OperationStock;

typedef struct {
    char nom[64];
    int quantite;
} Ingredient;

typedef struct {
    OperationStock operation;
    Ingredient ingredient;
} MessageStock;

/* la cuisine conserve les recettes pour le menu et pour les commandes des clients */
typedef struct {
    char *nom;
    Ingredient *ingredients;
    size_t nb_ingredients;
} Recette;

struct Cuisine {
    int vers_stock;
    int du_stock;
    int fd_arret;
    Recette *recettes;
    size_t nb_recettes;
    pthread_mutex_t mutex;
};

/* les gestionnaires de signaux demandent la fin du programme ou réveillent les boucles */
/* ces deux variables sont atomiques car un signal peut arriver sur un thread client */
static atomic_int fd_notification = -1;
static atomic_int arret_demande = 0;
static volatile sig_atomic_t lecture_stock = -1;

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

/* fermer le pipe de lecture du stock débloque read même si la cuisine reste silencieuse */
static void arreter_stock(int numero)
{
    (void)numero;
    int errno_sauve = errno;
    if (lecture_stock >= 0) {
        int fd = lecture_stock;
        lecture_stock = -1;
        close(fd);
    }
    errno = errno_sauve;
}

/* les lectures et écritures des pipes portent sur des messages de taille fixe */
static bool lire_complet(int fd, void *buffer, size_t taille)
{
    char *suite = buffer;
    while (taille > 0) {
        ssize_t lu = read(fd, suite, taille);
        if (lu < 0 && errno == EINTR) {
            continue;
        }
        if (lu <= 0) {
            return false;
        }
        suite += lu;
        taille -= (size_t)lu;
    }
    return true;
}

static bool ecrire_complet(int fd, const void *buffer, size_t taille)
{
    const char *suite = buffer;
    while (taille > 0) {
        ssize_t ecrit = write(fd, suite, taille);
        if (ecrit < 0 && errno == EINTR) {
            continue;
        }
        if (ecrit <= 0) {
            return false;
        }
        suite += ecrit;
        taille -= (size_t)ecrit;
    }
    return true;
}

/* le processus fils réutilise la liste du stock et répond à chaque opération */
static int gerer_stock(int lecture, int ecriture)
{
    lecture_stock = lecture;
    if (installer_signal(SIGINT, arreter_stock) < 0 ||
        installer_signal(SIGTERM, arreter_stock) < 0 ||
        installer_signal(SIGPIPE, arreter_stock) < 0) {
        perror("sigaction stock");
        arreter_stock(0);
        close(ecriture);
        return EXIT_FAILURE;
    }

    liste_t stock;
    if (!liste_init(&stock, 10)) {
        perror("liste_init");
        arreter_stock(0);
        close(ecriture);
        return EXIT_FAILURE;
    }

    MessageStock requete;
    while (lire_complet(lecture, &requete, sizeof(requete))) {
        const Ingredient *ingredient = &requete.ingredient;
        int resultat = -1;
        switch (requete.operation) {
            case STOCK_AJOUTER:
                /* la liste multiplie la quantité par 100 et cumule le résultat dans un entier */
                if (ingredient->quantite > 0 && ingredient->quantite <= INT_MAX / LOT_STOCK &&
                    get_quantity(&stock, ingredient->nom) <= INT_MAX - LOT_STOCK * ingredient->quantite) {
                    resultat = liste_ajouter(&stock, ingredient->nom, ingredient->quantite);
                }
                break;
            case STOCK_CONSULTER:
                resultat = get_quantity(&stock, ingredient->nom);
                break;
            case STOCK_PRENDRE:
                resultat = get_element(&stock, ingredient->nom, ingredient->quantite);
                break;
            case STOCK_AFFICHER:
                puts("Stock");
                liste_afficher(&stock);
                fflush(stdout);
                resultat = 0;
                break;
        }
        if (!ecrire_complet(ecriture, &resultat, sizeof(resultat))) {
            break;
        }
    }

    free(stock.element);
    free(stock.quantite);
    arreter_stock(0);
    close(ecriture);
    return EXIT_SUCCESS;
}

/* le mutex reste verrouillé pendant toute la durée de la requête et de sa réponse */
static int interroger_stock(Cuisine *cuisine, OperationStock operation,
                            const Ingredient *ingredient, int quantite)
{
    MessageStock message = {.operation = operation};
    if (ingredient != NULL) {
        message.ingredient = *ingredient;
        message.ingredient.quantite = quantite;
    }
    int resultat;
    if (!ecrire_complet(cuisine->vers_stock, &message, sizeof(message)) ||
        !lire_complet(cuisine->du_stock, &resultat, sizeof(resultat))) {
        return -1;
    }
    return resultat;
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
        if (interroger_stock(cuisine, STOCK_AFFICHER, NULL, 0) < 0) {
            fprintf(stderr, "Stock indisponible.\n");
        }
        pthread_mutex_unlock(&cuisine->mutex);
    }
    return false;
}

/* retire les espaces et les caractères de fin de ligne des fichiers csv du dépôt */
static char *nettoyer(char *texte)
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
static char *nom_du_fichier(const char *chemin)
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
static bool lire_ingredient(Recette *recette, char *nom, char *texte_quantite)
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

/* charge la recette entière avant de la rendre visible au serveur et au stock */
static bool lire_recette(const char *chemin, Recette *recette)
{
    FILE *fichier = fopen(chemin, "r");
    if (fichier == NULL) {
        return false;
    }

    char *ligne = NULL;
    size_t capacite = 0;
    bool valide = true;
    while (getline(&ligne, &capacite, fichier) != -1) {
        char *texte = nettoyer(ligne);
        if (*texte == '\0') {
            continue;
        }

        char *separateur = strchr(texte, ';');
        if (recette->nom == NULL) {
            recette->nom = separateur == NULL ? strdup(texte) : nom_du_fichier(chemin);
            if (recette->nom == NULL) {
                valide = false;
                break;
            }
            if (separateur == NULL) {
                continue;
            }
        }
        if (separateur == NULL) {
            valide = false;
            break;
        }
        *separateur = '\0';
        if (!lire_ingredient(recette, texte, separateur + 1)) {
            valide = false;
            break;
        }
    }
    valide = valide && !ferror(fichier) && feof(fichier) && recette->nb_ingredients > 0;
    free(ligne);
    fclose(fichier);
    return valide;
}

/* réapprovisionne le stock sous verrou et annule les ajouts précédents en cas de problème */
static bool approvisionner(Cuisine *cuisine, const Recette *recette)
{
    size_t livres = 0;
    for (; livres < recette->nb_ingredients; ++livres) {
        const Ingredient *ingredient = &recette->ingredients[livres];
        if (interroger_stock(cuisine, STOCK_AJOUTER, ingredient, ingredient->quantite) != 0) {
            while (livres > 0) {
                const Ingredient *livre = &recette->ingredients[--livres];
                interroger_stock(cuisine, STOCK_PRENDRE, livre, LOT_STOCK * livre->quantite);
            }
            return false;
        }
    }
    return true;
}

/* le mutex du tp 7 protège le menu et le réapprovisionnement en une seule opération */
static void charger_recette(Cuisine *cuisine, const char *chemin)
{
    Recette recette = {0};
    if (lire_recette(chemin, &recette)) {
        pthread_mutex_lock(&cuisine->mutex);
        Recette *menu = realloc(cuisine->recettes, (cuisine->nb_recettes + 1) * sizeof(*menu));
        if (menu != NULL) {
            cuisine->recettes = menu;
            if (approvisionner(cuisine, &recette)) {
                cuisine->recettes[cuisine->nb_recettes++] = recette;
                pthread_mutex_unlock(&cuisine->mutex);
                return;
            }
        }
        pthread_mutex_unlock(&cuisine->mutex);
    }

    fprintf(stderr, "Recette ignorée : %s\n", chemin);
    free(recette.nom);
    free(recette.ingredients);
}

/* le thread de recettes attend un chemin sur stdin ou la fermeture du pipe de contrôle */
static void *charger_recettes(void *argument)
{
    Cuisine *cuisine = argument;
    struct pollfd attente[] = {{STDIN_FILENO, POLLIN, 0}, {cuisine->fd_arret, POLLIN, 0}};
    char chemin[1024];
    size_t longueur = 0;
    bool invalide = false;

    for (;;) {
        if (poll(attente, 2, -1) < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll recettes");
            break;
        }
        if (attente[1].revents != 0) {
            break;
        }

        char caractere;
        ssize_t lu = read(STDIN_FILENO, &caractere, 1);
        if (lu < 0 && errno == EINTR) {
            continue;
        }
        if (lu < 0) {
            perror("lecture recettes");
            break;
        }
        if (lu == 0 || caractere == '\n') {
            if (longueur > 0 && chemin[longueur - 1] == '\r') {
                --longueur;
            }
            if (!invalide && longueur > 0) {
                chemin[longueur] = '\0';
                charger_recette(cuisine, chemin);
            }
            longueur = 0;
            invalide = false;
            if (lu == 0) {
                break;
            }
        } else if (longueur < sizeof(chemin) - 1 && caractere != '\0') {
            chemin[longueur++] = caractere;
        } else {
            invalide = true;
        }
    }
    return NULL;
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
        int disponible = interroger_stock(cuisine, STOCK_CONSULTER, ingredient, 0);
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
        if (interroger_stock(cuisine, STOCK_PRENDRE, ingredient, quantite * ingredient->quantite) != 1) {
            goto terminer;
        }
    }
    resultat = COMMANDE_OK;

terminer:
    pthread_mutex_unlock(&cuisine->mutex);
    return resultat;
}

/* le parent garde le serveur dans son thread principal comme dans le tp 4 */
static int lancer_cuisine(Cuisine *cuisine)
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

int main(void)
{
    /* les écritures vers une socket fermée sont traitées comme des erreurs de communication */
    if (installer_signal(SIGPIPE, SIG_IGN) < 0) {
        perror("sigaction SIGPIPE");
        return EXIT_FAILURE;
    }

    /* comme dans le tp 5 chaque processus garde uniquement les extrémités utiles */
    int fd_pere_fils[2], fd_fils_pere[2];
    if (pipe(fd_pere_fils) < 0) {
        perror("pipe cuisine-stock");
        return EXIT_FAILURE;
    }
    if (pipe(fd_fils_pere) < 0) {
        perror("pipe stock-cuisine");
        close(fd_pere_fils[READ]);
        close(fd_pere_fils[WRITE]);
        return EXIT_FAILURE;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        close(fd_pere_fils[READ]);
        close(fd_pere_fils[WRITE]);
        close(fd_fils_pere[READ]);
        close(fd_fils_pere[WRITE]);
        return EXIT_FAILURE;
    }
    if (pid == 0) {
        close(fd_pere_fils[WRITE]);
        close(fd_fils_pere[READ]);
        return gerer_stock(fd_pere_fils[READ], fd_fils_pere[WRITE]);
    }
    close(fd_pere_fils[READ]);
    close(fd_fils_pere[WRITE]);

    /* le parent lance les threads après la création du processus stock */
    Cuisine cuisine = {
        .vers_stock = fd_pere_fils[WRITE],
        .du_stock = fd_fils_pere[READ],
        .mutex = PTHREAD_MUTEX_INITIALIZER
    };
    int resultat = lancer_cuisine(&cuisine);

    /* les pipes restent ouverts pendant toute la durée du serveur même après la fin de stdin */
    close(cuisine.vers_stock);
    close(cuisine.du_stock);
    pid_t termine;
    int statut;
    do {
        termine = waitpid(pid, &statut, 0);
    } while (termine < 0 && errno == EINTR);
    if (termine < 0) {
        perror("waitpid");
    }

    /* tous les threads ont terminé avant la libération du menu partagé */
    for (size_t i = 0; i < cuisine.nb_recettes; ++i) {
        free(cuisine.recettes[i].nom);
        free(cuisine.recettes[i].ingredients);
    }
    free(cuisine.recettes);
    pthread_mutex_destroy(&cuisine.mutex);
    return resultat == 0 && termine == pid && WIFEXITED(statut) && WEXITSTATUS(statut) == 0
        ? EXIT_SUCCESS : EXIT_FAILURE;
}
