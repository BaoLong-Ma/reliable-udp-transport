#!/usr/bin/env python3
import argparse
import csv
import os
import sys

import matplotlib.pyplot as plt


def read_points(csv_path):
    points = []
    with open(csv_path, newline="", encoding="utf-8") as f:
        reader = csv.DictReader(f)
        expected = ["time_s", "event", "cwnd", "ssthresh", "base", "next_seq", "ack"]
        if reader.fieldnames != expected:
            raise ValueError(
                "Colonnes CSV inattendues. Attendu : " + ",".join(expected)
            )

        for row in reader:
            points.append(
                {
                    "time_s": float(row["time_s"]),
                    "event": row["event"],
                    "cwnd": float(row["cwnd"]),
                    "ssthresh": float(row["ssthresh"]),
                    "base": int(row["base"]),
                    "next_seq": int(row["next_seq"]),
                    "ack": int(row["ack"]),
                }
            )

    if not points:
        raise ValueError("Le CSV est vide.")

    return points


def build_plot(points, output_png, title):
    t = [p["time_s"] for p in points]
    cwnd = [p["cwnd"] for p in points]
    ssthresh = [p["ssthresh"] for p in points]

    loss_t = [p["time_s"] for p in points if p["event"] == "timeout"]
    loss_w = [p["cwnd"] for p in points if p["event"] == "timeout"]

    plt.figure(figsize=(11, 5))
    plt.step(t, cwnd, where="post", linewidth=2.0, label="cwnd (mesure)")
    plt.plot(t, ssthresh, linewidth=1.3, alpha=0.85, label="ssthresh")

    if loss_t:
        plt.scatter(loss_t, loss_w, marker="x", s=35, color="red", label="timeouts")

    plt.title(title)
    plt.xlabel("Temps (s)")
    plt.ylabel("Fenêtre de congestion (segments)")
    plt.grid(True, alpha=0.3)
    plt.legend()
    plt.tight_layout()
    os.makedirs(os.path.dirname(output_png) or ".", exist_ok=True)
    plt.savefig(output_png, dpi=150)


def main():
    parser = argparse.ArgumentParser(
        description="Génère un graphique cwnd à partir du CSV produit par CUBIC."
    )
    parser.add_argument(
        "--csv",
        default="results/csv_data/cubic_data.csv",
        help="CSV généré par ./bin/cubic",
    )
    parser.add_argument(
        "--out",
        default="results/generated_plots/cubic_cwnd_plot.png",
        help="PNG de sortie",
    )
    parser.add_argument(
        "--title",
        default="Évolution expérimentale de cwnd (CUBIC)",
        help="Titre du graphique",
    )
    args = parser.parse_args()

    if not os.path.exists(args.csv):
        print(f"CSV introuvable : {args.csv}", file=sys.stderr)
        sys.exit(1)

    points = read_points(args.csv)
    build_plot(points, args.out, args.title)

    print(f"Points lus : {len(points)}")
    print(f"Graphique généré : {args.out}")


if __name__ == "__main__":
    main()
