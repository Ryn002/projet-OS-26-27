# Projet OS — cuisine, stock et commandes

Cette version part de la branche `gestion-stock`. Elle conserve le `fork`, les
deux pipes anonymes, les commandes `A` (ajouter), `S` (afficher), `P` (prendre),
`Q` (consulter) et les fonctions `parent_*` / `child_*` de `cuisine.c`.
Le serveur et le client reprennent le travail de `main`, adapté à ce protocole.

## Compiler et lancer

Un compilateur C11 et les interfaces POSIX (pipes, sockets, pthreads) sont nécessaires.
Le script fonctionne avec Bash 3.2 ou ultérieur. Depuis le dossier du projet :

```sh
make
./afficheur-recettes.sh recettes/ | ./cuisine
```

Les exécutables sont générés localement et ne sont pas suivis dans Git.
Utiliser `make -B` pour forcer leur recompilation.

Dans un deuxième terminal, depuis le même dossier :

```sh
./commande menu
./commande plat 1
./commande plat 1 5
IP_CUISINE=127.0.0.1 ./commande menu
```

Le serveur écoute sur `127.0.0.1:3333`. Le client envoie `GET menu` ou
`GET plat <id> [quantité]`. Les réponses sont `OK`, `EPUISE <id>` ou `KO`.
La quantité par défaut est 1. Les identifiants sont attribués dans l'ordre de
chargement ; utiliser le menu pour les connaître.

## Recettes et stock

Un CSV conforme à l'énoncé contient directement des ingrédients :

```text
tomate;2
pomme de terre;3
```

Le nom du plat vient du nom du fichier. Les anciens CSV du dépôt avec une ligne
de titre restent acceptés. Les lignes vides, les fins de ligne LF/CRLF et les
espaces autour des champs sont acceptés. Les ingrédients identiques sont regroupés.
Une recette invalide ou vide est signalée sur stderr et n'est pas ajoutée au menu.
Chaque recette apporte 100 fois ses quantités au stock (`LOT_STOCK`).

Les quatre opérations du stock restent disponibles. Pour essayer les commandes
de débogage d'origine, lancer `./cuisine` directement, puis saisir par exemple :

```text
recettes/pizza.csv
affiche le stock
quantité de fromage
prend l'ingrédient fromage;1
```

Une fin de stdin arrête le chargement des recettes ; le serveur continue de servir
les clients jusqu'à son arrêt. Les nouveaux fichiers sont détectés par le script
toutes les 30 secondes ; modifier un CSV déjà présent ne le recharge pas.

## Répartition du code

- `cuisine.c` : création du stock, boucle de lecture des CSV dans un thread,
  commandes de débogage et échanges `parent_*` / `child_*`.
- `liste_projet.c/.h` : stockage des ingrédients et des quantités, comme dans la
  branche initiale, avec vérification des limites des entiers.
- `gestion_cuisine.c/.h` : menu, validation, approvisionnement, commandes de plats,
  synchronisation et gestion des signaux.
- `serveur.c/.h` : serveur TCP et un thread par client.
- `commande.c` : client et variable d'environnement `IP_CUISINE`.
- `communication.c/.h` : lectures et écritures complètes, avec reprise après EINTR.

Un même mutex protège le menu et l'ensemble « vérifier tous les ingrédients,
puis les retirer ». Une commande refusée pour manque d'ingrédients ne retire rien.
Les signaux réveillent le serveur par un pipe ; les opérations sur le stock sont
effectuées hors du gestionnaire de signal.

`kill -USR1 PID_CUISINE` affiche le stock. `Ctrl+C` ou `kill -INT PID_CUISINE`
arrête les threads, ferme les sockets/pipes, attend le processus stock et libère
la mémoire. `SIGPIPE` est traité sans arrêt brutal.

## Vérification

Le port 3333 doit être libre. Python 3 sert uniquement aux tests :

```sh
make test
SANITIZE=1 python3 tests/test_projet.py
```

Les tests compilent dans un dossier temporaire sans remplacer les exécutables du
dépôt. Ils couvrent les CSV, le protocole, l'épuisement, les commandes simultanées,
l'ajout de recettes à chaud, les signaux et la surveillance des fichiers.
Le test du script attend réellement son intervalle de 30 secondes.

## Limites connues

Deux cas limites d'arrêt restent à corriger : un chemin de recette désignant un
pipe nommé sans écrivain bloque son ouverture ; l'affichage d'un gros stock vers
un pipe stdout plein peut également empêcher l'arrêt sur SIGINT envoyé à la
cuisine seule. Les tests actuels ne couvrent pas ces deux blocages.

La compilation et les tests ont été exécutés sur macOS. Une validation sur les
machines Linux du cours reste à faire.
