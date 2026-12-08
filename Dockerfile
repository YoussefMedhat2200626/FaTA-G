FROM debian:bookworm-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ make python3 ca-certificates \
    && rm -rf /var/lib/apt/lists/*

RUN useradd -m -u 1000 user

WORKDIR /home/user/app
COPY --chown=user:user Makefile ./
COPY --chown=user:user include/ include/
COPY --chown=user:user src/ src/
COPY --chown=user:user gui/ gui/
COPY --chown=user:user benchmarks/ benchmarks/

USER user
RUN make -j"$(nproc)"

ENV HOST=0.0.0.0
ENV PORT=7860
EXPOSE 7860

CMD ["sh", "-c", "python3 gui/server.py --host 0.0.0.0 --port ${PORT:-7860}"]
