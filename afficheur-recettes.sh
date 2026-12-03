#!/usr/bin/env bash

# 1. Vérifier que le script reçoit un seul argument et que c'est un dossier.

if [[ $# -ne 1 || ! -d "$1" ]]; then
    printf 'Passe le chemin d’un dossier existant en argument.\n' >&2
    exit 1
fi




# 2. Convertir le chemin reçu en chemin absolu.

dossier_absolu=$(cd -- "$1" && pwd -P) || exit 1




# 3. Afficher les chemins absolus des fichiers .csv.

csv_connus=()
while IFS= read -r -d '' chemin; do
    csv_connus+=("$chemin")
done < <(find "$dossier_absolu" -type f -name '*.csv' -print0)

for chemin in "${csv_connus[@]}"; do
    printf '%s\n' "$chemin"
done



while sleep 30; do
    csv_actuels=()
    while IFS= read -r -d '' chemin; do
        csv_actuels+=("$chemin")
    done < <(find "$dossier_absolu" -type f -name '*.csv' -print0)

    for chemin in "${csv_actuels[@]}"; do
        for chemin_connu in "${csv_connus[@]}"; do
            if [[ "$chemin" == "$chemin_connu" ]]; then
                continue 2
            fi
        done

        printf '%s\n' "$chemin"
    done

    csv_connus=("${csv_actuels[@]}")
done
