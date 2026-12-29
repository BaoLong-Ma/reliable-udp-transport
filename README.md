# PCR — Protocole de transport fiable sur UDP

Ce projet implémente un protocole de transport fiable au-dessus d'UDP en C, avec
fenêtre glissante, acquittements sélectifs (SACK), vérification d'intégrité
CRC-32 et contrôle de congestion.

## Fonctionnalités

- **Fenêtre glissante** de 1024 segments avec tampon circulaire côté émetteur et récepteur.
- **SACK** : bitmap des segments reçus hors séquence pour éviter les retransmissions inutiles.
- **CRC-32** : calcul et vérification de l'intégrité de chaque segment.
- **Contrôle de congestion** :
  - `sender` : émission avec fenêtre fixe ;
  - `sender_newreno` : Slow Start, Congestion Avoidance, Fast Retransmit et Fast Recovery ;
  - `cubic` : Slow Start puis croissance cubique avec facteur `β = 0,7`.
- **Médium configurable** : pertes aléatoires et corruptions de bits.
- **Traces et benchmarks** : export CSV de `cwnd` pour CUBIC et scripts Python de génération de graphiques.

## Fonctionnement du protocole

### Format des messages

Les échanges utilisent deux types de structures définis dans `src/segment.h`.

**Segment de données (`data_t`)**

| Champ | Taille | Description |
| --- | ---: | --- |
| `seq_num` | 4 octets | Numéro de séquence du segment |
| `longueur` | 4 octets | Nombre d'octets utiles dans `payload` (`0` pour un segment de fin) |
| `payload` | 1024 octets | Données transportées |
| `crc` | 4 octets | CRC-32 calculé sur `seq_num`, `longueur` et `payload` |

**Acquittement (`ack_t`)**

| Champ | Taille | Description |
| --- | ---: | --- |
| `ack_num` | 4 octets | Prochain numéro de séquence attendu (ACK cumulatif) |
| `sack_bitmap` | 128 octets | Bitmap de 1024 bits des segments reçus en avance |

Tous les champs numériques sont convertis en boutisme réseau (`htonl` / `ntohl`)
avant l'envoi et après la réception.

### Fenêtre glissante et retransmission

L'émetteur conserve une copie des segments en vol dans `fenetre_tampon`.
La variable `base` correspond au plus ancien segment non acquitté et `next_seq`
au prochain numéro de séquence à envoyer. Le récepteur stocke les segments
arrivés hors séquence dans sa fenêtre de réception et renvoie un ACK avec la
bitmap SACK courante.

En cas de timeout (2 secondes), l'émetteur retransmet sélectivement les segments
qui ne sont ni acquittés ni marqués comme reçus par SACK.

### Contrôle d'intégrité

Le CRC-32 utilise le polynôme `0x04C11DB7`. À la réception, la longueur est
validée avant le calcul du CRC. Un segment corrompu ou hors fenêtre est ignoré,
puis un ACK est renvoyé pour signaler l'état courant de la réception.

### Contrôle de congestion

- **NewReno** : augmente `cwnd` exponentiellement en Slow Start, puis linéairement
  en Congestion Avoidance. Trois ACK dupliqués déclenchent un Fast Retransmit
  suivi d'un Fast Recovery ; un timeout ramène `cwnd` à 1.
- **CUBIC** : calcule une fenêtre cible `W(t) = C(t - K)^3 + W_max` avec
  `C = 0,4` et conserve 70 % de la fenêtre courante après une perte.

### Médium

Le médium relaie les paquets entre l'émetteur et le récepteur :

- chaque paquet est perdu avec la probabilité `taux_perte` ;
- pour les paquets émetteur → récepteur, des inversions de bits sont appliquées
  aléatoirement dans la charge utile avec `nb_corruptions` bits par paquet corrompu ;
- les paquets acquittés ou perdus sont journalisés sur la sortie standard.

## Arborescence

```text
.
├── src/
│   ├── segment.h        # Structures des segments et ACK
│   ├── crc.c / crc.h    # Calcul et vérification CRC-32
│   ├── sender.c         # Émetteur à fenêtre fixe
│   ├── sender_newreno.c # Émetteur avec contrôle de congestion NewReno
│   ├── cubic.c          # Émetteur avec contrôle de congestion CUBIC
│   ├── receiver.c       # Récepteur (fenêtre, SACK, écriture fichier)
│   └── medium.c         # Médium simulé (pertes, corruptions)
├── io_tests/            # Fichiers temporaires d'entrée/sortie
├── results/
│   ├── csv_data/        # Données CSV produites par CUBIC
│   ├── generated_plots/ # Graphiques générés
│   └── py/              # Scripts de benchmark et de tracé
├── Dockerfile
└── Makefile
```

Les répertoires `bin/` et `obj/` sont créés par la compilation.

## Prérequis

- `gcc`
- `make`
- `libc` avec support POSIX threads
- `python3` et `matplotlib` pour les scripts d'analyse

## Compilation

```bash
make
```

Pour supprimer les fichiers générés :

```bash
make clean
```

## Utilisation

### Sans médium

```bash
# Terminal 1 — récepteur
./bin/receiver <port_recepteur> <adresse> <port_emetteur> <fichier_sortie>

# Terminal 2 — émetteur
./bin/sender <port_emetteur> <adresse> <port_recepteur> <fichier_entree>
```

### Avec médium

Paramètres du médium :

- `taux_perte` dans `[0.0, 1.0]` ;
- `nb_corruptions` : nombre d'inversions de bits par paquet corrompu (`0` pour désactiver).

```bash
# Terminal 1 — médium
./bin/medium <port_send> <port_recv> <adresse> <port_emetteur> <adresse> <port_recepteur> <taux_perte> <nb_corruptions>

# Terminal 2 — récepteur
./bin/receiver <port_recepteur> <adresse> <port_recv> <fichier_sortie>

# Terminal 3 — émetteur
./bin/sender <port_emetteur> <adresse> <port_send> <fichier_entree>
```

Exemple complet sur IPv6 localhost :

```bash
# Terminal 1 — médium (5 % de pertes, 2 bits corrompus par paquet corrompu)
./bin/medium 5000 5003 ::1 5001 ::1 5002 0.05 2

# Terminal 2 — récepteur
./bin/receiver 5002 ::1 5003 io_tests/sortie.bin

# Terminal 3 — émetteur
./bin/sender 5001 ::1 5000 io_tests/entree.bin
```

### NewReno et CUBIC

Le fonctionnement est identique en remplaçant `./bin/sender` par
`./bin/sender_newreno` ou `./bin/cubic`.

```bash
./bin/sender_newreno <port_emetteur> <adresse> <port_send> <fichier_entree>
./bin/cubic <port_emetteur> <adresse> <port_send> <fichier_entree>
```

CUBIC écrit son suivi de fenêtre dans `results/csv_data/cubic_data.csv` par défaut.
Le chemin peut être remplacé via la variable d'environnement `CUBIC_CSV_PATH`.

## Benchmarks et graphiques

Les scripts doivent être lancés depuis la racine du projet, après compilation.

| Script | Description | Sortie principale |
| --- | --- | --- |
| `results/py/benchmark_newreno.py` | Temps et débit NewReno selon les pertes, puis selon la taille | `performance_loss_newreno.png`, `performance_filesize_newreno.png` |
| `results/py/benchmark_cubic.py` | Temps CUBIC selon la taille du fichier | `performance_filesize_cubic_multi_loss.png` |
| `results/py/plot_cwnd_newreno.py` | Évolution de `cwnd` pour NewReno | `cwnd_newreno_time.png` |
| `results/py/plot_cwnd_cubic.py` | Évolution de `cwnd` pour CUBIC depuis le CSV | `cubic_cwnd_plot.png` |
| `results/py/plot_time_vs_size_low_loss.py` | Temps NewReno selon la taille avec un taux de perte très faible | `performance_filesize_1e9.png` |

```bash
python3 results/py/benchmark_newreno.py
python3 results/py/benchmark_cubic.py
python3 results/py/plot_cwnd_newreno.py
python3 results/py/plot_cwnd_cubic.py
python3 results/py/plot_time_vs_size_low_loss.py
```

`plot_cwnd_cubic.py` lit le CSV produit par `./bin/cubic`. Lancez donc d'abord
une transmission CUBIC pour générer `results/csv_data/cubic_data.csv`.

Exemples de graphiques disponibles dans `results/generated_plots/` :

![Évolution de cwnd pour CUBIC](results/generated_plots/cubic_cwnd_plot.png)

![Temps vs taux de perte pour CUBIC](results/generated_plots/performance_loss_cubic.png)

## Docker

Un `Dockerfile` fournit un environnement reproductible avec les outils de
compilation, de test réseau et Python/matplotlib :

```bash
docker build -t pcr .
docker run --rm -it --name pcr --network host -v "$(pwd):/home/user" pcr

# Dans un autre terminal, pour lancer le second programme :
docker exec -it pcr bash
```

## Contributeurs

- [@BaoLong-Ma](https://github.com/BaoLong-Ma)
- [@solga333](https://github.com/solga333)
- [@Mitsukuni68](https://github.com/Mitsukuni68)
- [@Flute1029384756](https://github.com/Flute1029384756)
