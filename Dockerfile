FROM debian:latest

RUN apt-get update && apt-get install -y --no-install-recommends \
    gcc \
    make \
    libc6-dev \
    valgrind \
    strace \
    netcat-openbsd \
    iproute2 \
    net-tools \
    tshark \
    tcpdump \
    tmux \
    tmuxp \
    bc \
    time \
    python3 \
    python3-matplotlib \
    && rm -rf /var/lib/apt/lists/*

RUN useradd --create-home --shell /bin/bash user

USER user
WORKDIR /home/user

CMD ["/bin/bash"]
