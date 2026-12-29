import hashlib
import os
import subprocess
import time

import matplotlib.pyplot as plt

# Configuration des binaires et fichiers.
BIN_DIR = "./bin"
SENDER_BIN = os.path.join(BIN_DIR, "cubic")
RECEIVER_BIN = os.path.join(BIN_DIR, "receiver")
MEDIUM_BIN = os.path.join(BIN_DIR, "medium")
OUTPUT_FILE = "io_tests/output_bench_cubic.bin"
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
            str(loss_rate),
            "0",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    time.sleep(0.2)

    start_time = time.time()
    subprocess.run(
        [SENDER_BIN, PORT_SENDER, IP_LOCAL, PORT_MEDIUM_SEND, filename],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    duration = time.time() - start_time

    try:
        recv_proc.wait(timeout=2)
    except subprocess.TimeoutExpired:
        recv_proc.terminate()
    medium_proc.terminate()

    success = calculate_md5(filename) == calculate_md5(OUTPUT_FILE)
    return duration, success


def plot_loss_results(results):
    loss_rates = [r["loss_rate"] * 100 for r in results]
    durations = [r["duration"] for r in results]
    throughputs = [r["throughput"] for r in results]

    _, (ax1, ax2) = plt.subplots(1, 2, figsize=(12, 5))
    ax1.plot(loss_rates, durations, marker="o", color="b")
    ax1.set_title("Temps vs Pertes CUBIC (Fichier 1 Mo)")
    ax1.set_xlabel("Taux de perte (%)")
    ax1.set_ylabel("Temps (s)")
    ax1.grid(True)

    ax2.plot(loss_rates, throughputs, marker="s", color="r")
    ax2.set_title("Débit vs Pertes CUBIC (Fichier 1 Mo)")
    ax2.set_xlabel("Taux de perte (%)")
    ax2.set_ylabel("Débit (Ko/s)")
    ax2.grid(True)

    plt.tight_layout()
    out_path = os.path.join(PLOT_DIR, "performance_loss_cubic.png")
    os.makedirs(PLOT_DIR, exist_ok=True)
    plt.savefig(out_path)
    print(f"[Graphique] Courbes de perte CUBIC sauvegardées dans '{out_path}'")


def main():
    os.makedirs("io_tests", exist_ok=True)

    print("\n=== Test : Influence de la taille du fichier CUBIC (Perte 1e-9) ===")
    file_sizes = [0, 10, 20, 30, 40, 50]
    loss_rate = 1e-9
    size_results = []

    for sz in file_sizes:
        filename = f"io_tests/input_{sz}mo_cubic.bin"
        if not os.path.exists(filename):
            create_file(filename, sz)
        t, ok = run_test(filename, loss_rate)
        print(
            f"Taille {sz:>3} Mo | Temps {t:>6.2f}s | "
            f"{'OK' if ok else 'ÉCHEC'}"
        )
        size_results.append({"size": sz, "duration": t})

    sizes = [r["size"] for r in size_results]
    durations = [r["duration"] for r in size_results]

    plt.figure(figsize=(10, 6))
    plt.plot(sizes, durations, marker="o", linestyle="-", label=f"Perte {loss_rate}")
    plt.title("Temps de transfert CUBIC vs Taille du fichier")
    plt.xlabel("Taille du fichier (Mo)")
    plt.ylabel("Temps (s)")
    plt.legend()
    plt.grid(True)
    out_path = os.path.join(PLOT_DIR, "performance_filesize_cubic_multi_loss.png")
    os.makedirs(PLOT_DIR, exist_ok=True)
    plt.savefig(out_path)
    print(f"\n[Graphique] Courbe comparative sauvegardée dans '{out_path}'")

    # Nettoyage des fichiers temporaires.
    for sz in file_sizes:
        filename = f"io_tests/input_{sz}mo_cubic.bin"
        if os.path.exists(filename):
            os.remove(filename)
    if os.path.exists(OUTPUT_FILE):
        os.remove(OUTPUT_FILE)


if __name__ == "__main__":
    main()
