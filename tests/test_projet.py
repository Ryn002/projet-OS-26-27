#!/usr/bin/env python3
"""Tests fonctionnels : compilation temporaire, TCP, concurrence, CSV et signaux.
N'utilise que la bibliothèque standard Python et ne remplace pas les exécutables du dépôt.
"""
import concurrent.futures
import os
import select
from pathlib import Path
import shutil
import signal
import socket
import struct
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
ADDRESS = ('127.0.0.1', 3333)


def attendre(condition, timeout=5):
    limite = time.monotonic() + timeout
    while time.monotonic() < limite:
        if condition():
            return
        time.sleep(0.02)
    raise AssertionError('Condition non satisfaite avant le délai')


def requete(texte):
    with socket.create_connection(ADDRESS, timeout=3) as client:
        client.sendall(texte.encode())
        client.shutdown(socket.SHUT_WR)
        morceaux = []
        while True:
            data = client.recv(4096)
            if not data:
                return b''.join(morceaux).decode()
            morceaux.append(data)


def processus_enfants(pid):
    sortie = subprocess.check_output(['ps', '-axo', 'pid=,ppid='], text=True)
    return [int(a) for a, b in (ligne.split() for ligne in sortie.splitlines()) if int(b) == pid]


class ProjetTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Ne jamais envoyer de commandes à un serveur déjà lancé par l'utilisateur.
        try:
            connexion = socket.create_connection(ADDRESS, timeout=0.2)
        except OSError:
            pass
        else:
            connexion.close()
            raise RuntimeError('Le port 3333 est occupé : arrêter votre cuisine avant les tests.')
        cls.compilation = tempfile.TemporaryDirectory(prefix='os-tests-build-')
        cls.build = Path(cls.compilation.name)
        for fichier in ROOT.iterdir():
            if fichier.suffix in ('.c', '.h') or fichier.name == 'Makefile':
                shutil.copy2(fichier, cls.build / fichier.name)
        flags = '-std=c11 -Wall -Wextra -Werror -g'
        if os.environ.get('SANITIZE') == '1':
            flags += ' -fsanitize=address,undefined -fno-omit-frame-pointer'
        subprocess.run(['make', 'all', 'CFLAGS=' + flags], cwd=cls.build, check=True)

    @classmethod
    def tearDownClass(cls):
        cls.compilation.cleanup()

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='os-tests-data-')
        self.dossier = Path(self.temp.name)
        self.out_path = self.dossier / 'stdout'
        self.err_path = self.dossier / 'stderr'
        self.out = self.out_path.open('w')
        self.err = self.err_path.open('w')
        self.p = subprocess.Popen([str(self.build / 'cuisine')], stdin=subprocess.PIPE,
                                  stdout=self.out, stderr=self.err, start_new_session=True)
        self.clients = []
        def pret():
            if self.p.poll() is not None:
                raise AssertionError(self.err_path.read_text())
            try:
                return requete('GET menu\n').startswith('OK ')
            except OSError:
                return False
        attendre(pret)
        self.enfants = processus_enfants(self.p.pid)
        self.assertEqual(len(self.enfants), 1)

    def tearDown(self):
        for client in self.clients:
            client.close()
        if self.p.poll() is None:
            self.p.send_signal(signal.SIGINT)
            try:
                self.p.wait(timeout=5)
            except subprocess.TimeoutExpired:
                os.killpg(self.p.pid, signal.SIGKILL)
                self.p.wait()
                self.fail('La cuisine ne termine pas sur SIGINT')
        if self.p.stdin and not self.p.stdin.closed:
            self.p.stdin.close()
        self.out.close()
        self.err.close()
        erreur = self.err_path.read_text()
        self.assertNotIn('ERROR: AddressSanitizer', erreur)
        self.assertNotIn('runtime error:', erreur)
        self.assertEqual(self.p.returncode, 0, erreur)
        for pid in self.enfants:
            with self.assertRaises(ProcessLookupError, msg='Le stock doit être terminé et récupéré'):
                os.kill(pid, 0)
        self.temp.cleanup()

    def ligne(self, texte):
        self.p.stdin.write((texte + '\n').encode())
        self.p.stdin.flush()

    def charger(self, nom, contenu, titre=None):
        fichier = self.dossier / (nom + '.csv')
        fichier.write_bytes(contenu)
        self.ligne(str(fichier))
        attendre(lambda: (titre or nom) in requete('GET menu\n'))
        return fichier

    def test_csv_lf_et_epuisement(self):
        self.charger('simple', b'tomate;2\npomme;10\n\n')
        self.assertEqual(requete('GET plat 1 101\n'), 'EPUISE 1\n')
        self.assertEqual(requete('GET plat 1 99\n'), 'OK 1 99\n')
        self.assertEqual(requete('GET plat 1\n'), 'OK 1 1\n')
        self.assertEqual(requete('GET plat 1\n'), 'EPUISE 1\n')

    def test_csv_crlf_titre_doublons_et_sans_fin_de_ligne(self):
        self.charger('ancien', b'Recette test\r\n\r\n tomate ; 2\r\ntomate;3', 'Recette test')
        self.p.send_signal(signal.SIGUSR1)
        attendre(lambda: 'tomate 500' in self.out_path.read_text())
        self.assertEqual(requete('GET plat 1 100\n'), 'OK 1 100\n')
        self.assertEqual(requete('GET plat 1\n'), 'EPUISE 1\n')

    def test_refus_sans_retrait_partiel(self):
        self.charger('compose', b'commun;1\nrare;1\n')
        self.charger('seul', b'commun;1\n')
        self.assertEqual(requete('GET plat 1 100\n'), 'OK 1 100\n')
        self.assertEqual(requete('GET plat 1\n'), 'EPUISE 1\n')
        self.assertEqual(requete('GET plat 2 100\n'), 'OK 2 100\n')

    def test_commandes_simultanees(self):
        self.charger('concurrent', b'ingredient;1\n')
        with concurrent.futures.ThreadPoolExecutor(max_workers=24) as pool:
            resultats = list(pool.map(lambda _: requete('GET plat 1\n'), range(130)))
        self.assertEqual(resultats.count('OK 1 1\n'), 100)
        self.assertEqual(resultats.count('EPUISE 1\n'), 30)

    def test_agrandissement_stock_et_recettes_du_depot(self):
        contenu = ''.join(f'ingredient{i};{i + 1}\n' for i in range(25)).encode()
        self.charger('grand_stock', contenu)
        self.assertEqual(requete('GET plat 1 100\n'), 'OK 1 100\n')
        self.assertEqual(requete('GET plat 1\n'), 'EPUISE 1\n')
        for recette in sorted((ROOT / 'recettes').glob('*.csv')):
            self.ligne(str(recette))
        # Une recette témoin confirme que toutes les lignes précédentes ont été traitées.
        self.charger('fin_chargement', b'temoin;1\n')
        menu = requete('GET menu\n')
        # salade.csv est vide ; les neuf autres recettes doivent être utilisables.
        self.assertEqual(len(menu.splitlines()), 12)
        for identifiant in range(2, 11):
            self.assertEqual(requete(f'GET plat {identifiant}\n'), f'OK {identifiant} 1\n')

    def test_ajout_recettes_pendant_commandes(self):
        self.charger('depart', b'ingredient;1\n')
        client = socket.create_connection(ADDRESS, timeout=3)
        client.sendall(b'GET pl')
        self.clients.append(client)
        with concurrent.futures.ThreadPoolExecutor(max_workers=12) as pool:
            commandes = [pool.submit(requete, 'GET plat 1\n') for _ in range(60)]
            self.charger('nouvelle', b'ingredient;1\n')
            self.assertTrue(all(f.result() == 'OK 1 1\n' for f in commandes))
        self.assertEqual(requete('GET plat 2 140\n'), 'OK 2 140\n')
        self.assertEqual(requete('GET plat 1\n'), 'EPUISE 1\n')

    def test_requetes_invalides_et_fragmentees(self):
        self.charger('plat', b'a;1\n')
        for message in ('GET plat 999\n', 'GET plat\n', 'GET plat 0\n', 'GET plat 1 -2\n',
                        'GET plat 1 2147483648\n', 'GET plat 1 1 extra\n',
                        'GET menu extra\n', 'POST menu\n', 'GET\x00 menu\n', 'x' * 200 + '\n'):
            self.assertEqual(requete(message), 'KO\n', message)
        with socket.create_connection(ADDRESS, timeout=3) as client:
            for morceau in (b'GE', b'T pl', b'at 1', b' 2\n'):
                client.sendall(morceau)
                time.sleep(0.01)
            self.assertEqual(client.recv(1024), b'OK 1 2\n')

    def test_csv_invalides_sans_modification_stock(self):
        for i, contenu in enumerate((b'', b'a;2\nb;-1\n', b'a;2147483647\n',
                                     b'a;2\nb;texte\n', b'a;2\nb;1;2\n',
                                     b'a;2\n' + b'x' * 64 + b';1\n', b'a;1\x00triche\n')):
            fichier = self.dossier / f'invalide{i}.csv'
            fichier.write_bytes(contenu)
            self.ligne(str(fichier))
        self.charger('valide', b'a;1\n')
        self.assertEqual(requete('GET menu\n'), 'OK "Menu\n1.valide"\n')
        self.assertEqual(requete('GET plat 1 101\n'), 'EPUISE 1\n')
        self.assertEqual(requete('GET plat 1 100\n'), 'OK 1 100\n')

    def test_limites_entiers_et_annulation_restock(self):
        self.charger('grand', b'a;21474836\n')
        invalide = self.dossier / 'debordement.csv'
        invalide.write_bytes(b'b;1\na;1\n')
        self.ligne(str(invalide))
        self.charger('petit', b'b;1\n')
        self.assertEqual(requete('GET plat 2 101\n'), 'EPUISE 2\n')
        self.assertEqual(requete('GET plat 1 2147483647\n'), 'EPUISE 1\n')
        self.assertEqual(requete('GET plat 1 100\n'), 'OK 1 100\n')

    def test_commandes_stock_initiales(self):
        self.charger('stock', b'tomate;2\n')
        self.ligne("prend l'ingrédient tomate;1")
        self.ligne('quantité de tomate')
        self.ligne('affiche le stock')
        attendre(lambda: 'quantité de tomate est 199' in self.out_path.read_text())
        attendre(lambda: 'tomate 199' in self.out_path.read_text())
        self.assertEqual(requete('GET plat 1 100\n'), 'EPUISE 1\n')

    def test_client_et_variable_environnement(self):
        self.charger('client', b'a;1\n')
        commande = str(self.build / 'commande')
        env = dict(os.environ, IP_CUISINE='127.0.0.1')
        menu = subprocess.run([commande, 'menu'], env=env, capture_output=True, text=True, timeout=3)
        self.assertEqual(menu.returncode, 0, menu.stderr)
        self.assertIn('1.client', menu.stdout)
        for args, attendu in ((['plat', '1'], 'OK 1 1\n'), (['plat', '1', '2'], 'OK 1 2\n')):
            r = subprocess.run([commande] + args, env=env, capture_output=True, text=True, timeout=3)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout, attendu)
        r = subprocess.run([commande, 'menu'], env=dict(env, IP_CUISINE='invalide'),
                           capture_output=True, timeout=3)
        self.assertNotEqual(r.returncode, 0)
        for args in ([], ['plat'], ['plat', '1', '0'], ['plat', '1', '999999999999999999999']):
            r = subprocess.run([commande] + args, capture_output=True, timeout=3)
            self.assertNotEqual(r.returncode, 0)

    def test_fin_stdin_et_sigpipe(self):
        self.charger('persistant', b'a;1\n')
        self.p.stdin.close()
        self.p.send_signal(signal.SIGPIPE)
        client = socket.create_connection(ADDRESS, timeout=3)
        client.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('ii', 1, 0))
        client.sendall(b'GET menu\n')
        client.close()
        self.assertEqual(requete('GET plat 1\n'), 'OK 1 1\n')

    def test_sigint_avec_lignes_et_clients_incomplets(self):
        self.p.stdin.write(b'/chemin/incomplet')
        self.p.stdin.flush()
        for _ in range(5):
            client = socket.create_connection(ADDRESS, timeout=3)
            client.sendall(b'GET pl')
            self.clients.append(client)
        self.p.send_signal(signal.SIGINT)
        self.assertEqual(self.p.wait(timeout=5), 0)

    def test_sigint_groupe(self):
        self.charger('groupe', b'a;1\n')
        os.killpg(self.p.pid, signal.SIGINT)
        self.assertEqual(self.p.wait(timeout=5), 0)

    def test_arret_stock_sigpipe(self):
        self.charger('stock', b'a;1\n')
        os.kill(self.enfants[0], signal.SIGPIPE)
        # Une requête constate la rupture des pipes et déclenche l'arrêt propre.
        self.assertEqual(requete('GET plat 1\n'), 'KO\n')
        self.assertEqual(self.p.wait(timeout=5), 0)


class ScriptTest(unittest.TestCase):
    def test_detection_csv_et_absence_reemission(self):
        with tempfile.TemporaryDirectory(prefix='os-recettes-') as td:
            dossier = Path(td)
            ancien = dossier / 'ancien avec espaces.csv'
            ancien.write_text('a;1\n')
            (dossier / 'ignore.txt').write_text('b;1\n')
            p = subprocess.Popen([str(ROOT / 'afficheur-recettes.sh'), str(dossier)],
                                 stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                 start_new_session=True)
            def lire_ligne(timeout):
                self.assertTrue(select.select([p.stdout], [], [], timeout)[0],
                                'Le script doit publier le chemin dans les 30 secondes')
                return os.read(p.stdout.fileno(), 4096).decode()
            try:
                self.assertEqual(lire_ligne(3), str(ancien.resolve()) + '\n')
                ancien.write_text('a;2\n')
                nouveau = dossier / 'nouveau.csv'
                nouveau.write_text('c;1\n')
                self.assertEqual(lire_ligne(33), str(nouveau.resolve()) + '\n')
                self.assertFalse(select.select([p.stdout], [], [], 0.2)[0])
            finally:
                os.killpg(p.pid, signal.SIGTERM)
                _, erreur = p.communicate(timeout=3)
                self.assertEqual(erreur, b'')


if __name__ == '__main__':
    unittest.main(verbosity=2)
