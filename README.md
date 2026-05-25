# md-forwarder-proto

A minimal market-data relay prototype (UDP or ExaNIC ingress).

## Build

```bash
cmake -S . -B build
cmake --build build -j
```

## Run

### Server-side forwarder

Receives UDP packets on a local port and forwards them to a destination host/port.

```bash
./build/udp_forwarder 0.0.0.0 10000 192.168.1.10 10001
```

Use gbond CFFEX market-data source config (recommended on BC server):

```bash
./sh/run_gbond_cffex_forwarder.sh
```

All front-end/source/subscriber parameters are centralized in:

- `conf/forwarder.env`

You can keep site defaults in that file and override on demand with env vars.

The script defaults are copied from `gbond-240701/src/HtCxL2_cffex_broadcast_251010.cpp`:

- multicast group: `232.48.0.21`
- source port: `23110`
- local NIC IP: `10.220.12.136`

You can override them if needed:

```bash
UDP_FORWARDER_MCAST_GROUP=232.48.0.21 UDP_FORWARDER_MCAST_IFACE=10.220.12.136 \
LISTEN_HOST=0.0.0.0 LISTEN_PORT=23110 \
TRADE_HOST=127.0.0.1 TRADE_PORT=10001 \
DUMP_HOST=127.0.0.1 DUMP_PORT=10002 \
REMOTE_HOST=10.220.12.200 REMOTE_PORT=10003 \
./sh/run_gbond_cffex_forwarder.sh
```

Prioritized fanout (trade first, dump best-effort):

```bash
./build/udp_forwarder 0.0.0.0 10000 127.0.0.1 10001 127.0.0.1 10002
```

Prioritized fanout (trade + dump + remote best-effort):

```bash
./build/udp_forwarder 0.0.0.0 10000 127.0.0.1 10001 127.0.0.1 10002 10.10.10.20 10003
```

Notes:

- The first destination is always the trade destination and is sent first.
- Optional dump/remote destinations are sent with best-effort mode (drop under backpressure).
- Runtime stats include forwarding latency and per-destination sent/drop counters.

### Local shared-memory subscriber

Enable shared-memory publish in forwarder:

```bash
MD_FORWARDER_SHM_ENABLE=1 MD_FORWARDER_SHM_NAME=/mdfwd_ring0 \
GBOND_CFFEX_MD=exanic ./sh/run_gbond_cffex_forwarder.sh
```

Read from shared-memory ring and print latency distribution:

```bash
./build/shm_subscriber /mdfwd_ring0
```

Filter by symbol text (for example TL2609):

```bash
./build/shm_subscriber /mdfwd_ring0 TL2609
```

The subscriber prints `avg/min/p50/p95/p99/max` and packet counters (`total/lost/trunc`).

### Local receiver

Receives the forwarded packets on your local machine.

```bash
./build/udp_receiver 0.0.0.0 10001
```

Print only TL2609 packets:

```bash
./build/udp_receiver 0.0.0.0 10001 TL2609
```

## Notes

- This prototype does raw UDP relay only: receive one packet, forward one packet.
- For low latency, keep the forwarder lightweight and avoid extra parsing/logging.
- If you later need multiple local consumers, prefer local shared-memory fanout and reserve UDP for remote distribution.
