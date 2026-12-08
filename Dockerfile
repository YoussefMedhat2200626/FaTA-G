FROM debian:bookworm-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
    g++ make python3 ca-certificates \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /app
COPY Makefile ./
COPY include/ include/
COPY src/ src/
COPY gui/ gui/
COPY benchmarks/ benchmarks/

RUN make -j"$(nproc)"

ENV HOST=0.0.0.0
ENV PORT=8080
EXPOSE 8080

CMD ["sh", "-c", "python3 gui/server.py --host 0.0.0.0 --port ${PORT:-8080}"]
