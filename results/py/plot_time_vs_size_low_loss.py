import hashlib
import os
import subprocess
import time

import matplotlib.pyplot as plt

# Configuration des binaires et fichiers.
BIN_DIR = "./bin"
SENDER_BIN = os.path.join(BIN_DIR, "sender_newreno")
RECEIVER_BIN = os.path.join(BIN_DIR, "receiver")
MEDIUM_BIN = os.path.join(BIN_DIR, "medium")
OUTPUT_FILE = "results/py/tmp_output.bin"
INPUT_DIR = "results/py/tmp_inputs"
PLOT_DIR = "results/generated_plots"

# Paramètres réseau locaux.
PORT_SENDER = "5001"
PORT_MEDIUM_SEND = "5000"
PORT_MEDIUM_RECV = "5003"
PORT_RECEIVER = "5002"
IP_LOCAL = "::1"


def calculate_md5(fname):
    hash_md5 = hashlib.md5()
    if not os.path.exists(fname):
        return None
    with open(fname, "rb") as f:
        for chunk in iter(lambda: f.read(4096), b""):
            hash_md5.update(chunk)
    return hash_md5.hexdigest()


def create_file(name, size_mb):
    os.makedirs(os.path.dirname(name), exist_ok=True)
    with open(name, "wb") as f:
        f.write(os.urandom(int(size_mb * 1024 * 1024)))


def run_test(filename, loss_rate):
    if os.path.exists(OUTPUT_FILE):
        os.remove(OUTPUT_FILE)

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
            f"{loss_rate:.12f}",
            "0",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    time.sleep(0.5)

    start_time = time.time()
    subprocess.run(
        [SENDER_BIN, PORT_SENDER, IP_LOCAL, PORT_MEDIUM_SEND, filename],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    duration = time.time() - start_time

    try:
        recv_proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        recv_proc.terminate()
    medium_proc.terminate()

    success = calculate_md5(filename) == calculate_md5(OUTPUT_FILE)
    return duration, success


def main():
    loss_rate = 1e-9
    file_sizes = [1, 5, 10, 20, 30, 40, 50]
    results = []

    print(f"Benchmark NewReno : temps vs taille (perte {loss_rate})")

    for sz in file_sizes:
        input_file = os.path.join(INPUT_DIR, f"input_{sz}m.bin")
        if not os.path.exists(input_file):
            print(f"Création du fichier de {sz} Mo...")
            create_file(input_file, sz)

        print(f"Test en cours : {sz} Mo...", end=" ", flush=True)
        t, ok = run_test(input_file, loss_rate)
        if ok:
            print(f"OK ({t:.2f}s)")
            results.append((sz, t))
        else:
            print("ÉCHEC")

    if results:
        sizes, durations = zip(*results)
        plt.figure(figsize=(10, 6))
        plt.plot(sizes, durations, marker="o", linestyle="-", color="blue",
                 linewidth=2)
        plt.title(
            f"Temps de transfert NewReno vs Taille du fichier "
            f"(taux de perte {loss_rate})"
        )
        plt.xlabel("Taille du fichier (Mo)")
        plt.ylabel("Temps (secondes)")
        plt.grid(True, which="both", linestyle="--", alpha=0.7)

        output_plot = os.path.join(PLOT_DIR, "performance_filesize_1e9.png")
        os.makedirs(PLOT_DIR, exist_ok=True)
        plt.savefig(output_plot)
        print(f"Graphique sauvegardé dans : {output_plot}")

    if os.path.exists(OUTPUT_FILE):
        os.remove(OUTPUT_FILE)
    for sz in file_sizes:
        f = os.path.join(INPUT_DIR, f"input_{sz}m.bin")
        if os.path.exists(f):
            os.remove(f)
    if os.path.exists(INPUT_DIR):
        os.rmdir(INPUT_DIR)


if __name__ == "__main__":
    main()
