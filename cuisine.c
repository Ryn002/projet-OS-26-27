#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/wait.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include "liste_projet.h"
#include "gestion_cuisine.h"
#include "communication.h"

#define READ 0
#define WRITE 1

liste_t ma_liste;
bool child_add_element(int read_fd, int write_fd);
bool child_afficher_liste(int write_fd);
bool child_get_element(int read_fd, int write_fd);
bool child_get_quantity(int read_fd, int write_fd);

/* Le stock est mono-thread : fermer sa lecture réveille son read. */
static volatile sig_atomic_t lecture_stock = -1;
static void arreter_stock(int numero)
{
    (void)numero;
    int erreur = errno;
    if (lecture_stock >= 0) {
        int fd = lecture_stock;
        lecture_stock = -1;
        close(fd);
    }
    errno = erreur;
}

int main(void)
{
    struct sigaction action = {.sa_handler = SIG_IGN};
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGPIPE, &action, NULL) < 0) {
        perror("sigaction SIGPIPE");
        return EXIT_FAILURE;
    }

    int fd_pere_fils[2], fd_fils_pere[2]; // Les deux pipes de gestion-stock.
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
        perror("le fork a échoué !");
        close(fd_pere_fils[READ]);
        close(fd_pere_fils[WRITE]);
        close(fd_fils_pere[READ]);
        close(fd_fils_pere[WRITE]);
        return EXIT_FAILURE;
    }
    else if (pid > 0) {
        close(fd_pere_fils[READ]);
        close(fd_fils_pere[WRITE]);

        Cuisine cuisine = {
            .vers_stock = fd_pere_fils[WRITE],
            .du_stock = fd_fils_pere[READ],
            .mutex = PTHREAD_MUTEX_INITIALIZER
        };
        /* Le serveur et la boucle charger_recettes ci-dessous travaillent en parallèle. */
        int resultat = lancer_cuisine(&cuisine);

        close(fd_pere_fils[WRITE]);
        close(fd_fils_pere[READ]);
        int statut;
        pid_t termine;
        do {
            termine = waitpid(pid, &statut, 0);
        } while (termine < 0 && errno == EINTR);
        if (termine < 0) perror("waitpid");
        for (size_t i = 0; i < cuisine.nb_recettes; ++i) {
            liberer_recette(&cuisine.recettes[i]);
        }
        free(cuisine.recettes);
        pthread_mutex_destroy(&cuisine.mutex);
        return resultat == 0 && termine == pid && WIFEXITED(statut) && WEXITSTATUS(statut) == 0
            ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    else {
        close(fd_pere_fils[WRITE]);
        close(fd_fils_pere[READ]);
        lecture_stock = fd_pere_fils[READ];
        action.sa_handler = arreter_stock;
        if (sigaction(SIGINT, &action, NULL) < 0 ||
            sigaction(SIGTERM, &action, NULL) < 0 ||
            sigaction(SIGPIPE, &action, NULL) < 0 || !liste_init(&ma_liste, 10)) {
            perror("initialisation stock");
            arreter_stock(0);
            close(fd_fils_pere[WRITE]);
            return EXIT_FAILURE;
        }

        char commande;
        while (lire_complet(fd_pere_fils[READ], &commande, 1)) {
            bool succes;
            if (commande == 'A') {
                succes = child_add_element(fd_pere_fils[READ], fd_fils_pere[WRITE]);
            } else if (commande == 'S') {
                succes = child_afficher_liste(fd_fils_pere[WRITE]);
            } else if (commande == 'P') {
                succes = child_get_element(fd_pere_fils[READ], fd_fils_pere[WRITE]);
            } else if (commande == 'Q') {
                succes = child_get_quantity(fd_pere_fils[READ], fd_fils_pere[WRITE]);
            } else {
                break;
            }
            if (!succes) break;
        }
        arreter_stock(0);
        close(fd_fils_pere[WRITE]);
        free(ma_liste.element);
        free(ma_liste.quantite);
    }
    return EXIT_SUCCESS;
}

/* La boucle de lecture initiale est conservée dans un thread pour laisser le
   serveur accepter des clients pendant que stdin attend de nouvelles recettes. */
void *charger_recettes(void *argument)
{
    Cuisine *cuisine = argument;
    int write_fd = cuisine->vers_stock, read_fd = cuisine->du_stock;
    char chemin[1024];
    ssize_t longueur;
    printf("la cuisine prend les recettes\n\n");
    fflush(stdout);

    while ((longueur = lire_chemin(cuisine, chemin, sizeof(chemin))) != -1) {
        if (longueur == 0) continue;
        if (strcmp(chemin, "affiche le stock") == 0) {
            pthread_mutex_lock(&cuisine->mutex);
            parent_afficher_liste(write_fd, read_fd);
            pthread_mutex_unlock(&cuisine->mutex);
            continue;
        }

        const char prefixe[] = "prend l'ingrédient ";
        if (strncmp(chemin, prefixe, sizeof prefixe - 1) == 0) {
            char *ingredient_demande = chemin + sizeof prefixe - 1;
            char *separateur = strchr(ingredient_demande, ';');
            Recette demande = {0};
            if (separateur != NULL) {
                *separateur = '\0';
                if (recette_ajouter_ingredient(&demande, ingredient_demande, separateur + 1)) {
                    Ingredient *ing = &demande.ingredients[0];
                    pthread_mutex_lock(&cuisine->mutex);
                    int res = parent_get_element(write_fd, read_fd, ing->nom, ing->quantite);
                    pthread_mutex_unlock(&cuisine->mutex);
                    printf("Retrait de %s : %s\n", ing->nom, res == 1 ? "OK" : "impossible");
                }
            }
            liberer_recette(&demande);
            fflush(stdout);
            continue;
        }

        const char prefixe_q[] = "quantité de ";
        if (strncmp(chemin, prefixe_q, sizeof prefixe_q - 1) == 0) {
            char *ingredient_demande_q = nettoyer(chemin + sizeof prefixe_q - 1);
            if (*ingredient_demande_q != '\0' && strlen(ingredient_demande_q) < 64) {
                pthread_mutex_lock(&cuisine->mutex);
                int res = parent_get_quantity(write_fd, read_fd, ingredient_demande_q);
                pthread_mutex_unlock(&cuisine->mutex);
                printf("quantité de %s est %d\n", ingredient_demande_q, res);
            }
            fflush(stdout);
            continue;
        }

        FILE *recette = fopen(chemin, "r");
        if (recette == NULL) {
            perror("recette");
            continue;
        }
        char *ingredient = NULL;
        size_t capacite_ing = 0;
        ssize_t longueur_ing;
        Recette nouvelle = {0};
        bool valide = true;
        while ((longueur_ing = getline(&ingredient, &capacite_ing, recette)) != -1) {
            if (memchr(ingredient, '\0', (size_t)longueur_ing) != NULL) {
                valide = false;
                break;
            }
            // Enlever uniquement les fins de ligne présentes (LF ou CRLF).
            while (longueur_ing > 0 && (ingredient[longueur_ing - 1] == '\n' ||
                                       ingredient[longueur_ing - 1] == '\r')) {
                ingredient[--longueur_ing] = '\0';
            }
            char *texte = nettoyer(ingredient);
            if (*texte == '\0') continue;
            char *separateur = strchr(texte, ';');
            // Les anciens CSV avec titre et les CSV de l'énoncé sont acceptés.
            if (nouvelle.nom == NULL) {
                nouvelle.nom = separateur == NULL ? strdup(texte) : nom_du_fichier(chemin);
                if (nouvelle.nom == NULL) {
                    valide = false;
                    break;
                }
                if (separateur == NULL) continue;
            }
            if (separateur == NULL) {
                valide = false;
                break;
            }
            *separateur = '\0';
            if (!recette_ajouter_ingredient(&nouvelle, texte, separateur + 1)) {
                valide = false;
                break;
            }
        }
        valide = valide && !ferror(recette) && feof(recette) && nouvelle.nb_ingredients > 0;
        free(ingredient);
        fclose(recette);
        // Attendre la validation de toute la recette avant de modifier le stock.
        if (!valide || !cuisine_ajouter_recette(cuisine, &nouvelle)) {
            fprintf(stderr, "Recette ignorée : %s\n", chemin);
        } else {
            printf("Recette ajoutée : %s\n", chemin);
            fflush(stdout);
        }
        liberer_recette(&nouvelle);
    }
    return NULL;
}

/* Les réponses servent maintenant aussi au serveur, au lieu d'être seulement
   affichées. Une rupture du pipe demande l'arrêt propre de la cuisine. */
static int erreur_stock(void)
{
    perror("communication avec le stock");
    raise(SIGTERM);
    return -1;
}

int parent_get_quantity(int write_fd, int read_fd, const char *ingredient_demande_q)
{
    char nom[64] = {0};
    snprintf(nom, sizeof(nom), "%s", ingredient_demande_q);
    int res;
    if (!ecrire_complet(write_fd, "Q", 1) ||
        !ecrire_complet(write_fd, nom, sizeof(nom)) ||
        !lire_complet(read_fd, &res, sizeof(res))) return erreur_stock();
    return res;
}

bool child_get_quantity(int read_fd, int write_fd)
{
    char ingredient_demande_q[64];
    if (!lire_complet(read_fd, ingredient_demande_q, 64)) return false;
    ingredient_demande_q[63] = '\0';
    int res = get_quantity(&ma_liste, ingredient_demande_q);
    return ecrire_complet(write_fd, &res, sizeof(res));
}

int parent_get_element(int write_fd, int read_fd, const char *ingredient_demande, int quantite_demandee)
{
    char nom[64] = {0};
    snprintf(nom, sizeof(nom), "%s", ingredient_demande);
    int res;
    if (!ecrire_complet(write_fd, "P", 1) ||
        !ecrire_complet(write_fd, nom, sizeof(nom)) ||
        !ecrire_complet(write_fd, &quantite_demandee, sizeof(quantite_demandee)) ||
        !lire_complet(read_fd, &res, sizeof(res))) return erreur_stock();
    return res;
}

bool child_get_element(int read_fd, int write_fd)
{
    char ingredient_demande[64];
    int quantite_demandee;
    if (!lire_complet(read_fd, ingredient_demande, 64) ||
        !lire_complet(read_fd, &quantite_demandee, sizeof(quantite_demandee))) return false;
    ingredient_demande[63] = '\0';
    int res = get_element(&ma_liste, ingredient_demande, quantite_demandee);
    return ecrire_complet(write_fd, &res, sizeof(res));
}

int parent_add_element(int write_fd, int read_fd, const char *element, int n_unite)
{
    char nom[64] = {0};
    snprintf(nom, sizeof(nom), "%s", element);
    int res;
    if (!ecrire_complet(write_fd, "A", 1) ||
        !ecrire_complet(write_fd, nom, sizeof(nom)) ||
        !ecrire_complet(write_fd, &n_unite, sizeof(n_unite)) ||
        !lire_complet(read_fd, &res, sizeof(res))) return erreur_stock();
    return res;
}

bool child_add_element(int read_fd, int write_fd)
{
    char element[64];
    int n_unite;
    if (!lire_complet(read_fd, element, 64) ||
        !lire_complet(read_fd, &n_unite, sizeof(n_unite))) return false;
    element[63] = '\0';
    int res = liste_ajouter(&ma_liste, element, n_unite);
    return ecrire_complet(write_fd, &res, sizeof(res));
}

int parent_afficher_liste(int write_fd, int read_fd)
{
    int res;
    if (!ecrire_complet(write_fd, "S", 1) ||
        !lire_complet(read_fd, &res, sizeof(res))) return erreur_stock();
    return res;
}

bool child_afficher_liste(int write_fd)
{
    printf("\n=== STOCK ===\n");
    int res = liste_afficher(&ma_liste);
    printf("===============\n");
    fflush(stdout);
    return ecrire_complet(write_fd, &res, sizeof(res));
}
