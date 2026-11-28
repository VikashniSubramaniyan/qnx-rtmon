<h1 align="center">QNX-RTMON</h1>

<p align="center">Real-time system monitoring, fault detection and recovery framework on QNX Neutrino</p>

<p align="center">
  <img src="https://img.shields.io/badge/RTOS-QNX%20Neutrino%208.0-1f6feb?style=flat-square" alt="QNX Neutrino 8.0" />
  <img src="https://img.shields.io/badge/Language-C-555555?style=flat-square" alt="C" />
  <img src="https://img.shields.io/badge/Threads-POSIX-2ea043?style=flat-square" alt="POSIX threads" />
</p>

---

## Overview

A multithreaded C service that runs on a QNX Neutrino target, watches system readings, classifies faults and reports the matching recovery action. State is exposed as JSON over HTTP for a web dashboard. Developed as a team course project.

In this version the readings are **simulated** and recovery actions are **reported, not executed**.

## Features

- Worker, monitor and HTTP server threads running concurrently
- Mutex-protected shared state
- Threshold-based fault classification
- On-demand fault injection for testing and demonstration
- JSON status interface over HTTP

## Architecture

```mermaid
flowchart LR
    B[Web dashboard on host] <-->|HTTP and JSON, port 8080| H
    subgraph Target[QNX target]
        H[HTTP server thread]
        M[Monitor thread, 2 s]
        W[Worker thread, 1 s]
        S[(System state, mutex M)]
        F[(Injection flag, mutex F)]
        H -->|set| F
        F -->|read and clear| M
        M -->|update| S
        W -->|cycle count| S
        S -->|read| H
    end
```

## Fault Handling

| Fault code | Trigger | Recovery response reported |
| --- | --- | --- |
| `WORKER_HEARTBEAT_LOST` | Heartbeat fault injected | Worker restart requested |
| `HIGH_CPU_USAGE` | CPU above 85 % | Non-critical workload throttled |
| `HIGH_TEMPERATURE` | Temperature above 75 °C | Thermal protection action requested |
| `HIGH_MEMORY_USAGE` | Memory above 90 % | Memory service recovery requested |

An injected fault lasts for one monitoring cycle.

## HTTP Interface

| Endpoint | Purpose |
| --- | --- |
| `GET /status` | Current system state |
| `GET /inject?type=<name>` | Inject `cpu`, `temperature`, `memory` or `heartbeat` |

Sample response from `/status`:

```json
{
  "cpu": 96.0,
  "temperature": 56.0,
  "memory": 66.0,
  "status": "FAULT",
  "fault": "HIGH_CPU_USAGE",
  "recovery": "Non-critical workload throttled (demo)",
  "cycle": 131,
  "faults_detected": 1,
  "recoveries": 1,
  "last_update": "2026-11-18 14:32:12"
}
```

## Repository Structure

```
qnx-rtmon/
├── Makefile
├── README.md
└── src/
    └── rtos_monitor.c
```

## Getting Started

Requirements: QNX Software Development Platform 8.0 and a QNX x86_64 target or virtual machine.

1. Open a terminal with the QNX environment set up.
2. Run `make`. The binary is created at `build/rtos_monitor`.
3. Copy it to the target and run it.
4. From the host, open `http://<QNX-IP>:8080/status`.

The web dashboard is not yet included in this repository.

## Known Limitations

- CPU, temperature and memory values come from a simulation routine.
- Recovery handlers only record and print the selected action.
- The monitor does not check the worker cycle count; heartbeat loss is raised only by injection.
- Thread priorities and QNX message passing are not yet used.
- Unknown injection types are ignored, although the reply still reports `accepted`.
- The HTTP service handles one request at a time and has no authentication.

## Future Work

- Measure real CPU, temperature and memory values on the target
- Assign priorities to the monitor and recovery paths
- Split worker and monitor into processes using QNX message passing and pulses
- Implement and verify real recovery handlers
- Record detection latency and recovery time
