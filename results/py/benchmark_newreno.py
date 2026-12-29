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
OUTPUT_FILE = "io_tests/output_bench.bin"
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
    ax1.set_title("Temps vs Pertes (Fichier 1 Mo)")
    ax1.set_xlabel("Taux de perte (%)")
    ax1.set_ylabel("Temps (s)")
    ax1.grid(True)

    ax2.plot(loss_rates, throughputs, marker="s", color="r")
    ax2.set_title("Débit vs Pertes (Fichier 1 Mo)")
    ax2.set_xlabel("Taux de perte (%)")
    ax2.set_ylabel("Débit (Ko/s)")
    ax2.grid(True)

    plt.tight_layout()
    out_path = os.path.join(PLOT_DIR, "performance_loss_newreno.png")
    os.makedirs(PLOT_DIR, exist_ok=True)
    plt.savefig(out_path)
    print(f"[Graphique] Courbes de perte sauvegardées dans '{out_path}'")


def plot_size_results(results):
    sizes = [r["size"] for r in results]
    durations = [r["duration"] for r in results]

    plt.figure(figsize=(8, 5))
    plt.plot(sizes, durations, marker="D", color="g", linestyle="--")
    plt.title("Temps de transfert vs Taille du fichier (Perte 1 %)")
    plt.xlabel("Taille du fichier (Mo)")
    plt.ylabel("Temps (s)")
    plt.grid(True)
    out_path = os.path.join(PLOT_DIR, "performance_filesize_newreno.png")
    os.makedirs(PLOT_DIR, exist_ok=True)
    plt.savefig(out_path)
    print(f"[Graphique] Courbe de taille sauvegardée dans '{out_path}'")


def main():
    os.makedirs("io_tests", exist_ok=True)

    print("\n=== Test 1 : Influence du taux de perte (Fichier 1 Mo) ===")
    input_1mo = "io_tests/input_1mo.bin"
    create_file(input_1mo, 1)
    loss_rates = [0.0, 0.01, 0.02, 0.05, 0.10]
    loss_results = []
    for lr in loss_rates:
        t, ok = run_test(input_1mo, lr)
        throughput = 1024 / t if t > 0 else 0.0
        print(
            f"Perte {lr * 100:>4.1f} % | Temps {t:>6.2f}s | "
            f"Débit {throughput:>8.2f} Ko/s | {'OK' if ok else 'ÉCHEC'}"
        )
        loss_results.append(
            {"loss_rate": lr, "duration": t, "throughput": throughput}
        )
    plot_loss_results(loss_results)

    print("\n=== Test 2 : Influence de la taille du fichier (Perte 1 %) ===")
    file_sizes = [1, 5, 10, 20, 50]
    size_results = []
    for sz in file_sizes:
        filename = f"io_tests/input_{sz}mo.bin"
        if not os.path.exists(filename):
            create_file(filename, sz)
        t, ok = run_test(filename, 0.01)
        print(f"Taille {sz:>3} Mo | Temps {t:>6.2f}s | {'OK' if ok else 'ÉCHEC'}")
        size_results.append({"size": sz, "duration": t})
    plot_size_results(size_results)

    # Nettoyage des fichiers temporaires.
    for sz in file_sizes:
        path = f"io_tests/input_{sz}mo.bin"
        if os.path.exists(path):
            os.remove(path)
    if os.path.exists(input_1mo):
        os.remove(input_1mo)
    if os.path.exists(OUTPUT_FILE):
        os.remove(OUTPUT_FILE)


if __name__ == "__main__":
    main()
