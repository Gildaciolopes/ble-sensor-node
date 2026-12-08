# BLE Sensor Node Constitution

## Core Principles

### I. Honest README (NON-NEGOTIABLE)

- A roadmap checkbox in `README.md` MUST be ticked only when the item has automated tests and CI
  is green on `main`.
- The repository MUST NOT claim hardware results that were not produced. With no ESP32 board,
  BLE on the ESP32 is labelled "build-only, not tested on hardware" until real hardware exists.
- Results that only the owner can produce (BLE on a physical iPhone) are reported as such, with
  the date and setup, and never inferred by an agent.

Rationale: the repository is a public portfolio piece linked from a CV; any recruiter may open it
at any time, so every claim must be verifiable.

### II. Portable C++17 Core

- `core/` MUST be standard C++17 with no I/O, no threads, no platform headers and no dynamic
  allocation in the hot path.
- Time MUST come from an injected clock and bytes MUST leave through an injected transport.
- Exceptions MUST NOT cross the C API boundary (`core/include/bsn/c_api.h`).
- Warnings are errors (`-Wall -Wextra -Wpedantic -Wconversion -Werror`) on Clang and GCC.

Rationale: the same core runs on the ESP32, macOS, iOS and Linux, and stays testable on a laptop.

### III. Spec and Code Move Together

- A change to the frame layout, message types, NACK reasons, BLE UUIDs or any state machine MUST
  update `docs/` and the affected tests in the same commit.
- Each feature is specified in `specs/NNN-*/` before implementation; the spec, plan and tasks
  are kept consistent with the merged code.

Rationale: the protocol is the product; documentation that drifts from code is a defect.

### IV. Deterministic Tests First

- Protocol code (encoder/decoder, streaming parser, resync, reliable transfer, chunking, state
  machines) MUST be developed test-first.
- Randomised tests (fuzzing, fault injection: drop, duplicate, reorder, corrupt) MUST use fixed
  seeds and produce identical results on every run and every compiler.
- Byte-level behaviour MUST be pinned by fixed test vectors.
- Every invalid state transition MUST be rejected and covered by a test.

Rationale: reliability over an unreliable link is the project's central claim and must be proven
reproducibly, not assumed.

### V. Thin Platform Adapters

- Swift (macOS simulator, iOS app) MUST reach the core only through the C API.
- BLE adapters (CoreBluetooth, NimBLE) and the UART adapter contain wiring only; protocol and
  state logic live in `core/` or in Swift types testable without Bluetooth (fake central behind a
  protocol).

Rationale: Bluetooth cannot run in CI, simulators or containers, so logic outside adapters is the
only logic that can be continuously verified.

### VI. No Secrets in the Repository

- Signing certificates, provisioning profiles, Apple team IDs, API keys and `.env` files MUST
  NOT be committed. Xcode projects are generated (XcodeGen or SwiftPM) and CI builds unsigned.

Rationale: the repository is public.

## Hardware Reality and Constraints

- Real BLE path: macOS app (`CBPeripheralManager`, peripheral) ↔ iPhone 15 on iOS 26 (central).
- The iOS Simulator has no Bluetooth: it is used for UI and fake-central tests only.
- Wokwi has no Bluetooth: the ESP32 firmware uses UART there.
- Linux checks run in Docker Compose (Ubuntu 24.04 + GCC); containers have no Bluetooth, so Linux
  covers build, unit tests and the CLI, never live BLE.
- Code, comments, docs and commit messages are written in English.

## Development Workflow and Quality Gates

- One feature per Spec Kit cycle: specify → clarify → plan → tasks → analyze → implement →
  diff review → README and docs update → commit on branch `NNN-name` → PR → merge only with
  green CI.
- Every commit on `main` MUST leave CI green.
- Gates: `make build && make test && make lint`; `make test-linux`; `make firmware` when `core/`
  or `firmware/` changes.
- Small commits with English messages.

## Governance

This constitution, together with `AGENTS.md`, supersedes other practices in this repository.
Amendments are made through `/speckit-constitution`, recorded with a semantic version bump
(MAJOR: principle removed or redefined; MINOR: principle or section added; PATCH: wording) and
reflected in `AGENTS.md` when a non-negotiable rule changes. Every plan runs the Constitution
Check, and every review verifies compliance; deviations require a written justification in the
plan's complexity tracking.

**Version**: 1.0.0 | **Ratified**: 2026-12-08 | **Last Amended**: 2026-12-08
