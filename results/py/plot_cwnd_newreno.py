import os
import subprocess
import time

import matplotlib.pyplot as plt

# Configuration des binaires et fichiers.
BIN_DIR = "./bin"
SENDER_BIN = os.path.join(BIN_DIR, "sender_newreno")
RECEIVER_BIN = os.path.join(BIN_DIR, "receiver")
MEDIUM_BIN = os.path.join(BIN_DIR, "medium")
INPUT_FILE = "io_tests/input_plot.bin"
OUTPUT_FILE = "io_tests/output_plot.bin"
PLOT_DIR = "results/generated_plots"

# Paramètres réseau locaux.
PORT_SENDER = "5001"
PORT_MEDIUM_SEND = "5000"
PORT_MEDIUM_RECV = "5003"
PORT_RECEIVER = "5002"
IP_LOCAL = "::1"


def create_file(name, size_mb):
    with open(name, "wb") as f:
        f.write(os.urandom(int(size_mb * 1024 * 1024)))


def run_and_plot(loss_rate=0.02):
    os.makedirs("io_tests", exist_ok=True)
    if not os.path.exists(INPUT_FILE):
        create_file(INPUT_FILE, 5)

    if os.path.exists(OUTPUT_FILE):
        os.remove(OUTPUT_FILE)

    print(f"Lancement du test NewReno avec {loss_rate * 100} % de perte...")

    recv_proc = subprocess.Popen(
        [RECEIVER_BIN, PORT_RECEIVER, IP_LOCAL, PORT_MEDIUM_RECV, OUTPUT_FILE],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    medium_proc = subprocess.Popen(
        [
            MEDIUM_BIN,
            PORT_MEDIUM_SEND,
            PORT_MEDIUM_RECV,
            IP_LOCAL,
            PORT_SENDER,
            IP_LOCAL,
            PORT_RECEIVER,
            str(loss_rate),
            "0",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    time.sleep(0.5)

    sender_proc = subprocess.Popen(
        [SENDER_BIN, PORT_SENDER, IP_LOCAL, PORT_MEDIUM_SEND, INPUT_FILE],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )

    times = []
    cwnds = []

    # Lecture en temps réel des lignes PLOT_CWND émises par l'émetteur.
    for line in sender_proc.stdout:
        if line.startswith("PLOT_CWND"):
            parts = line.split()
            if len(parts) == 3:
                times.append(float(parts[1]))
                cwnds.append(float(parts[2]))

    sender_proc.wait()
    try:
        recv_proc.wait(timeout=2)
    except subprocess.TimeoutExpired:
        recv_proc.terminate()
    medium_proc.terminate()

    if not times:
        print("Erreur : aucun log PLOT_CWND capturé.")
        return

    plt.figure(figsize=(12, 6))
    plt.plot(times, cwnds, label="NewReno CWND", color="blue", linewidth=1)
    plt.title(f"Contrôle de congestion NewReno (pertes = {loss_rate * 100} %)")
    plt.xlabel("Temps (s)")
    plt.ylabel("Fenêtre de congestion (paquets)")
    plt.grid(True, linestyle="--", alpha=0.7)
    plt.legend()

    output_png = os.path.join(PLOT_DIR, "cwnd_newreno_time.png")
    os.makedirs(PLOT_DIR, exist_ok=True)
    plt.savefig(output_png)
    print(f"Graphique sauvegardé dans {output_png}")

    if os.path.exists(INPUT_FILE):
        os.remove(INPUT_FILE)
    if os.path.exists(OUTPUT_FILE):
        os.remove(OUTPUT_FILE)


if __name__ == "__main__":
    run_and_plot()
