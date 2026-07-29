# score::mw::diag — C++ Diagnostics API Usage Guide

This directory contains the type-safe C++ user-facing diagnostic API for `score/mw/diag`. Pure C++ interface library exposing **UDS (Unified Diagnostic Services)**, **DTC (Diagnostic Trouble Code)** and **SOVD (Service-oriented Vehicle Diagnostics)** abstractions for user application software. The library defines clean abstract interfaces that allow users to implement diagnostic functionality without coupling their business logic to the runtime internals; the diagnostic middleware provides the concrete runtime behind them.

---

## Table of Contents

1. [Introduction](#1-introduction)
2. [Architecture Overview](#2-architecture-overview)
3. [Exposed APIs & Abstraction Levels](#3-exposed-apis--abstraction-levels)
4. [Prerequisites & Build Guide](#4-prerequisites--build-guide)
5. [Common Types](#5-common-types)
6. [Interface Implementation Patterns](#6-interface-implementation-patterns)
   - [6.1 Simplified Base Adapters](#61-simplified-base-adapters-recommended-for-fast-reads)
   - [6.2 Full Async Interfaces](#62-full-async-interfaces-context-aware--cancellation)
   - [6.3 Typed Serialization Adapters](#63-typed-serialization-adapters)
   - [6.4 Handler Registration Workflow & Builder API](#64-handler-registration-workflow--builder-api)
7. [UDS API Usage](#7-uds-api-usage)
   - [7.1 Read Data By Identifier (RDBI)](#71-read-data-by-identifier-rdbi)
   - [7.2 Write Data By Identifier (WDBI)](#72-write-data-by-identifier-wdbi)
   - [7.3 Generic Data Identifier (RDBI + WDBI)](#73-generic-data-identifier-rdbi--wdbi)
   - [7.4 Routine Control](#74-routine-control)
   - [7.5 Generic Service](#75-generic-service)
   - [7.6 Serialization API](#76-serialization)
8. [DTC API Usage](#8-dtc-api-usage)
   - [8.1 DTC Interface & Status Reporting](#81-dtc-interface--status-reporting)
   - [8.2 DTC Builder & Strongly Typed Identifiers](#82-dtc-builder--strongly-typed-identifiers)
   - [8.3 Debouncing Configurations](#83-debouncing-configurations)
9. [SOVD API Usage (TODO)](#9-sovd-api-usage-todo)
10. [Error Handling & Negative Response Codes](#10-error-handling--negative-response-codes)
11. [Complete Lifecycle & Sequence Flows](#11-complete-lifecycle--sequence-flows)
12. [Best Practices](#12-best-practices)
13. [Key Headers & API Reference](#13-key-headers--api-reference)
14. [Diagrams](#14-diagrams)

---

## 1. Introduction

`score::mw::diag` is a middleware library for score diagnostics. The public Diag C++ API lives in this directory (`score/mw/diag`). It provides common types and groups the user-facing APIs into three orthogonal areas of functionality:

| Area | ISO Standard | Purpose |
| :--- | :--- | :--- |
| **UDS** | ISO 14229-1:2020 | UDS-oriented services, reads, writes and routine control |
| **DTC** | ISO 14229-1 | Application-driven fault monitoring and storage |
| **SOVD** | ISO 17978-3:2025 | SOVD-oriented data resources and operations *(TODO)* |

### Key Design Principles
* **Decoupled Business Logic:** Applications implement clean abstract interfaces without managing raw diagnostic frames.
* **Dual Abstraction:** Developers can choose between fast synchronous adapters or context-aware async handlers.
* **Compile-time Safety:** Strong template constraints (`static_assert` using `detail::HasFromBytesFactory<T>`) guarantee correct payload serialization and write handling before compilation succeeds.

### Quick Concept Map

#### DTC Concepts
| Concept | Interface / Type |
| :--- | :--- |
| Fault status reporting & callbacks | `score::mw::diag::dtc::DTC` |
| Fluent DTC creation | `score::mw::diag::dtc::Builder` |
| Type-safe identifiers | `MonitorIdentifier`, `EventIdentifier`, `ConditionIdentifier` |
| Debouncing configuration | `score::mw::diag::dtc::Debounce` |

#### Compilable Example
A runnable end-to-end C++ example — the compiler-verified counterpart of `example.rs` — lives at:  
[examples/example.cpp](examples/example.cpp)

---

## 2. Architecture Overview
```text
┌─────────────────────────────────────────────────────────────────────────────────┐
│                           User Application Software                             │
│  ┌──────────────────────────┐  ┌───────────────────────┐  ┌──────────────────┐  │
│  │ Typed Data Structures    │  │ Custom Handler Logic  │  │ Fault Monitors   │  │
│  │ (Serializable/Handlers)  │  │ (Simple* / Async)     │  │ (dtc::DTC)       │  │
│  └────────────┬─────────────┘  └───────────┬───────────┘  └────────┬─────────┘  │
└───────────────┼────────────────────────────┼───────────────────────┼────────────┘
                │                            │                       │
┌───────────────▼────────────────────────────▼───────────────────────│────────────┐
│                    Serialization & Abstraction Layer               │            │
│  ┌──────────────────────────┐  ┌───────────────────────┐           │            │
│  │ Serialized* Templates    │  │ Simple* Base Adapters │           │            │
│  └────────────┬─────────────┘  └───────────┬───────────┘           │            │
└───────────────┼────────────────────────────┼───────────────────────│────────────┘
                │                            │                       │
┌───────────────▼────────────────────────────▼───────────────────────│────────────┐
│                      Registration & Bundling Layer                 │            │
│  ┌──────────────────────────────────────────────────────────────┐  │            │
│  │ DiagnosticServicesCollectionBuilder                          │  │            │
│  └────────────┬─────────────────────────────────────────────────┘  │            │
└───────────────┼────────────────────────────────────────────────────┼────────────┘
                │ (Builds DiagnosticServicesCollection)              │
┌───────────────▼────────────────────────────────────────────────────▼────────────┐
│                         Diagnostic Middleware Runtime                           │
│                     (Provided by the platform at runtime)                       │
└─────────────────────────────────────────────────────────────────────────────────┘
```
> **Note:** Architecture will be extended with an SOVD layer — see [§9 SOVD](#9-sovd-api-usage-todo).

**Key design principle:** This library contains **only abstract interfaces and common types**. User application code depends on these interfaces. The diagnostic runtime that the platform provides supplies the concrete implementations at link time or via dependency injection.

---

## 3. Exposed APIs & Abstraction Levels

The library provides two primary abstraction tiers for UDS service handlers:

### Full Async Interfaces (`std::future<Result<T>>`)
* **Classes:** `ReadDataByIdentifier`, `WriteDataByIdentifier`, `GenericDataIdentifier`, `RoutineControl`, `GenericService`.
* **Use Case:** Long-running operations, asynchronous execution, or requests requiring session/security context (`MetaData`) and cancellation tokens (`stop_token`).

### Simplified Base Adapters (`Result<T>`)
* **Classes:** `SimpleReadDataByIdentifier`, `SimpleWriteDataByIdentifier`, `SimpleGenericDataIdentifier`, `SimpleRoutineControl`, `SimpleGenericService`.
* **Use Case:** Fast, non-blocking, context-free operations. Implementors override simple synchronous methods returning `Result<T>` directly. The adapter internally bridges these to the full async interface via `std::promise` and `std::future`.

### API Mapping Summary

| Area | UDS Service / SID | Full Async Interface | Simplified Adapter |
| :--- | :--- | :--- | :--- |
| **Read DID** | Service 0x22 | `ReadDataByIdentifier` | `SimpleReadDataByIdentifier` |
| **Write DID** | Service 0x2E | `WriteDataByIdentifier` | `SimpleWriteDataByIdentifier` |
| **Combined DID** | Service 0x22 + 0x2E | `GenericDataIdentifier` (inherits RDBI + WDBI) | `SimpleGenericDataIdentifier` |
| **Routine Control** | Service 0x31 | `RoutineControl` | `SimpleRoutineControl` |
| **Generic Service** | Custom / Vendor | `GenericService` | `SimpleGenericService` |

### Key Library Infrastructure
* **Typed Serialization Adapters:** (`SerializedReadDataByIdentifier`, `SerializedWriteDataByIdentifier`, `SerializedGenericDataIdentifier`, `SerializedRoutineControl`) — bridge between raw UDS byte buffers and strongly-typed application payloads.
* **`DiagnosticServicesCollectionBuilder`:** Fluent builder that bundles registered handlers into a `DiagnosticServicesCollection` passive bundle.
* **`NegativeResponseCode` & `RangedNrc`:** Covering all standardized NRC values from ISO 14229-1:2020, Table A.1, plus the `VehicleManufacturerSpecificCNC` (0xF0–0xFE) ranged wrapper.

---

## 4. Prerequisites & Build Guide

```sh
# Clone the Repository
git clone [https://github.com/eclipse-score/inc_diagnostics.git](https://github.com/eclipse-score/inc_diagnostics.git)
cd inc_diagnostics

# Build the Library
bazel build --config=score_diag_x86_64_linux //score/mw/diag/...

# Run the Unit Tests
bazel test --config=score_diag_x86_64_linux //score/mw/diag/...
```

### Key Types from the Score Platform

Three key items from the broader platform appear in this API:

| Symbol | Header | Purpose |
| :--- | :--- | :--- |
| `score::unexpect` | `"score/result/result.h"` | Tag for constructing an error-carrying `Result` — analogous to `std::unexpect` (C++23) |
| `score::cpp::span<const std::byte>` | Exposed via `"score/mw/diag/byte_types.h"` | C++17 non-owning byte range; `ByteView` is a typedef over it |
| `score::cpp::stop_token` | Exposed via `<score/stop_token.hpp>` | Cooperative cancellation token passed to long-running async requests |

```cpp
#include "score/result/result.h"  // for score::unexpect

// Return an error from any interface method:
return score::cpp::make_unexpected(score::mw::diag::uds::NegativeResponseCode::ConditionsNotCorrect);

```
### Runtime Dependency

This library defines **only abstract interfaces and common types**. Concrete implementations are supplied by the diagnostic middleware runtime. `DtcFactory`, `DtcBuilder` and `DtcStorageGuard` are injected into your code by that runtime.

---

## 5. Common Types

All interfaces share these fundamental types:

```cpp
#include "score/mw/diag/byte_types.h"                 // ByteVector, ByteView
#include "score/mw/diag/diag_result.h"                // Result<T>
#include "score/mw/diag/uds/negative_response_code.h"// NegativeResponseCode
#include "score/mw/diag/uds/meta_data.h"               // MetaData
```

| Type | Definition | Description |
| :--- | :--- | :--- |
| `ByteVector` | `std::vector<std::byte>` | Owning byte buffer — use for return values |
| `ByteView` | `score::cpp::span<const std::byte>` | Non-owning read-only view — use for input parameters |
| `Result<T>` | `score::result::Result<T, NegativeResponseCode>` | Result type holding either value `T` or a `NegativeResponseCode` |
| `Result<void>` | `score::result::Result<void, NegativeResponseCode>` | Success with no payload; failure holds an `NRC` |
| `MetaData` | `class MetaData` | Request context provided by runtime (e.g., `GetSession()`, `GetSecurityLevel()`) |

---

## 6. Interface Implementation Patterns

### 6.1 Simplified Base Adapters (Recommended for Fast Reads)

For non-blocking operations, derive from the `Simple*` base adapters:

```cpp
#include "score/mw/diag/uds/read_data_by_identifier.h"
#include "score/mw/diag/uds/write_data_by_identifier.h"

// 1. Read-Only DID Handler (Service 0x22)
class VehicleSpeedReadHandler final : public score::mw::diag::uds::SimpleReadDataByIdentifier
{
  public:
    score::mw::diag::uds::Result<score::mw::diag::ByteVector> Read() override
    {
        uint16_t speed = GetCurrentVehicleSpeed();
        return score::mw::diag::ByteVector{
            static_cast<std::byte>(speed >> 8),
            static_cast<std::byte>(speed & 0xFF)
        };
    }
};

// 2. Write-Only DID Handler (Service 0x2E)
class DisplayBrightnessWriteHandler final : public score::mw::diag::uds::SimpleWriteDataByIdentifier
{
  public:
    score::mw::diag::uds::Result<void> Write(score::mw::diag::ByteView input) override
    {
        if (input.size() != 1U)
        {
            return score::cpp::make_unexpected(
                score::mw::diag::uds::NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat);
        }

        SetDisplayBrightness(static_cast<uint8_t>(input[0]));
        return {};
    }
};
```

---

### 6.2 Full Async Interfaces (Context-Aware / Cancellation)

When your application requires request context (`MetaData`) or long-running execution with cancellation support:

```cpp
#include "score/mw/diag/uds/routine_control.h"
#include <future>

class ActuatorSelfTestRoutine final : public score::mw::diag::uds::RoutineControl
{
  public:
    std::future<score::mw::diag::uds::Result<score::mw::diag::ByteVector>> Start(
        score::mw::diag::ByteView input,
        const score::mw::diag::uds::MetaData& meta_data,
        score::cpp::stop_token stop_token) override
    {
        std::promise<score::mw::diag::uds::Result<score::mw::diag::ByteVector>> promise;

        // Verify active diagnostic session level
        if (meta_data.GetSession() != 0x03) // Extended Diagnostic Session
        {
            promise.set_value(score::cpp::make_unexpected(
                score::mw::diag::uds::NegativeResponseCode::ConditionsNotCorrect));
            return promise.get_future();
        }

        // Trigger asynchronous test execution...
        promise.set_value(score::mw::diag::ByteVector{std::byte{0x00}}); // Positive reply
        return promise.get_future();
    }

    std::future<score::mw::diag::uds::Result<score::mw::diag::ByteVector>> Stop(
        score::mw::diag::ByteView input,
        const score::mw::diag::uds::MetaData& meta_data,
        score::cpp::stop_token stop_token) override
    {
        std::promise<score::mw::diag::uds::Result<score::mw::diag::ByteVector>> promise;
        promise.set_value(score::mw::diag::ByteVector{});
        return promise.get_future();
    }

    std::future<score::mw::diag::uds::Result<score::mw::diag::ByteVector>> RequestResults(
        score::mw::diag::ByteView input,
        const score::mw::diag::uds::MetaData& meta_data,
        score::cpp::stop_token stop_token) override
    {
        std::promise<score::mw::diag::uds::Result<score::mw::diag::ByteVector>> promise;
        promise.set_value(score::mw::diag::ByteVector{std::byte{0x01}}); // Success status
        return promise.get_future();
    }
};
```
---

### 6.3 Typed Serialization Adapters

Eliminate raw byte manipulation using template adapters (`serialization.h`).

```cpp
// Step 1: Define a Serializable Data Structure

#include "score/mw/diag/uds/serialization_base.h"

struct EngineParamsPayload final : public score::mw::diag::uds::Serializable
{
    uint16_t rpm{0};
    uint8_t coolant_temp{0};

    [[nodiscard]] score::mw::diag::uds::Result<score::mw::diag::ByteVector> Serialize() const override
    {
        return score::mw::diag::ByteVector{
            static_cast<std::byte>(rpm >> 8),
            static_cast<std::byte>(rpm & 0xFF),
            static_cast<std::byte>(coolant_temp)
        };
    }

    static score::mw::diag::uds::Result<EngineParamsPayload> FromBytes(score::mw::diag::ByteView input)
    {
        if (input.size() != 3U)
        {
            return score::cpp::make_unexpected(
                score::mw::diag::uds::NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat);
        }
        uint16_t parsed_rpm = (static_cast<uint16_t>(input[0]) << 8) | static_cast<uint16_t>(input[1]);
        return EngineParamsPayload{parsed_rpm, static_cast<uint8_t>(input[2])};
    }
};

// Step 2: Implement a Typed WriteHandler

class EngineParamsWriteHandler final : public score::mw::diag::uds::WriteHandler<EngineParamsPayload>
{
  public:
    score::mw::diag::uds::Result<void> HandleWrite(EngineParamsPayload payload) override
    {
        UpdateEngineParameters(payload.rpm, payload.coolant_temp);
        return {};
    }
};

// Step 3: Instantiate via SerializedGenericDataIdentifier

#include "score/mw/diag/uds/serialization.h"

// Combines RDBI (0x22) and WDBI (0x2E) into a single typed adapter instance
auto generic_did_adapter = std::make_unique<
    score::mw::diag::uds::SerializedGenericDataIdentifier<EngineParamsPayload, EngineParamsWriteHandler>>(
        EngineParamsPayload{800, 90}, // Initial readable snapshot value
        EngineParamsWriteHandler{}    // Handler called upon Write()
);
> **Note:** Important Note on Snapshot Behavior: SerializedGenericDataIdentifier stores a snapshot of EngineParamsPayload provided at construction time. Performing a Write() executes HandleWrite(), but does not mutate the internal snapshot returned by subsequent Read() calls. If Read() needs to reflect dynamic state changes after a Write(), implement GenericDataIdentifier directly.

```
---

### 6.4 Handler Registration Workflow & Builder API

""""The registration pattern uses `DiagnosticServicesCollectionBuilder` to construct, validate, and bundle handlers into a container that can be consumed by the platform runtime's `ServiceRegistrar`.

### Lifetime Management Model
1. **Handle Object (`DiagnosticJobCollection`)**: Base class for lifetime management. Holding the returned `std::unique_ptr<DiagnosticJobCollection>` maintains active registrations with the diagnostic middleware runtime. Dropping or destroying the pointer signals to the runtime that the handlers should be unregistered.
2. **Passive Bundle (`DiagnosticServicesCollection`)**: Subclass of `DiagnosticJobCollection` that owns registered handler pointers (`ReadDids`, `WriteDids`, `GenericDataIds`, `Routines`, `GenericServices`).
   > **Note:** `DiagnosticServicesCollection` is purely a passive container. Calling `.Build()` does not automatically offer services on the vehicle network; the resulting collection must be handed over to the runtime `ServiceRegistrar`.

### Fluent Registration Overloads
For every service category (`WithReadDid`, `WithWriteDid`, `WithDataId`, `WithRoutine`, `WithGenericService`), the builder provides two overloads:
* **Explicit Ownership Transfer**: Accepts an existing `std::unique_ptr<Base>` instance.
* **In-Place Construction**: Accepts variadic arguments `Args&&...` and constructs the target handler `T` in-place using `std::make_unique<T>(std::forward<Args>(args)...)`.

### Strict Validation Steps during `Build()`
When `.Build()` is invoked on an lvalue builder instance, it enforces the following checks before producing the collection:
1. **Null Pointer Verification**: Ensures that no registered handler entry across any category contains a `nullptr`. Fails with `NegativeResponseCode::ConditionsNotCorrect` if a null handler is detected.
2. **Global Identifier Uniqueness**: Ensures that service identifier keys are unique across **all** handler categories combined (`read_dids_`, `write_dids_`, `data_ids_`, `routines_`, `generic_services_`). Reusing the same string identifier key across different categories will trigger `NegativeResponseCode::ConditionsNotCorrect`.
3. **Container Transfer**: Moves all internal vectors into the newly created `DiagnosticServicesCollection` instance, leaving the builder empty."""

Handlers are assembled using `DiagnosticServicesCollectionBuilder`. The builder verifies ID uniqueness across all service types and guarantees no `nullptr` instances are accepted.
> **Note:** All builder methods (With*) and Build() are lvalue-ref-qualified (&). They must be invoked on a named builder instance and cannot be chained on temporary rvalue objects.

```cpp
#include "score/mw/diag/uds/diagnostic_services_collection_builder.h"

using namespace score::mw::diag::uds;

score::result::Result<std::unique_ptr<DiagnosticServicesCollection>, NegativeResponseCode> AssembleDiagnosticServices()
{
    DiagnosticServicesCollectionBuilder builder;

    // 1. Register pre-constructed handler via unique_ptr
    builder.WithReadDid("F190", std::make_unique<VehicleSpeedReadHandler>());

    // 2. Register via in-place construction
    builder.WithWriteDid<DisplayBrightnessWriteHandler>("F191");

    // 3. Register Serialized Generic Data Identifier
    builder.WithDataId("F192", std::move(generic_did_adapter));

    // 4. Register Routine Control
    builder.WithRoutine<ActuatorSelfTestRoutine>("0301");

    // 5. Finalize and validate collection
    auto collection_result = builder.Build();
    if (!collection_result.has_value())
    {
        // Fails with NegativeResponseCode::ConditionsNotCorrect if duplicate IDs or nullptr entries exist
        return score::cpp::make_unexpected(collection_result.error());
    }

    return collection_result;
}
```

---

## 7. UDS API Usage

> For exhaustive per-method examples and error-case variants, see `user_facing_api_examples.md`.

### 7.1 Read Data By Identifier (RDBI)
* **Header:** `score/mw/diag/uds/read_data_by_identifier.h`
* **ISO Service:** 0x22
* **Usage:** Implement `ReadDataByIdentifier` (or `SimpleReadDataByIdentifier`) and override `Read()` to respond to tester RDBI requests.
Return a `Result<ByteVector>` with the encoded payload on success, or an NRC error on failure.

---

### 7.2 Write Data By Identifier (WDBI)
* **Header:** `score/mw/diag/uds/write_data_by_identifier.h`
* **ISO Service:** 0x2E
* **Usage:** Implement `WriteDataByIdentifier` (or `SimpleWriteDataByIdentifier`) and override `Write(ByteView)` to accept tester WDBI requests.
Validate input size and value ranges before committing; return `Result<void>` on success or an NRC on failure.

---

### 7.3 Generic Data Identifier (RDBI + WDBI)
* **Header:** `score/mw/diag/uds/generic_data_identifier.h`
* **Usage:** Use `GenericDataIdentifier` (or `SimpleGenericDataIdentifier`) when the same DID must handle both read (0x22) and write (0x2E) requests. Inherits from both read and write interfaces.

---

### 7.4 Routine Control
* **Header:** `score/mw/diag/uds/routine_control.h`
* **ISO Service:** 0x31
* **Usage:** `RoutineControl` provides sub-functions:

| Method | Sub-function | Purpose |
| :--- | :--- | :--- |
| `Start()` | 0x01 | Start the routine |
| `Stop()` | 0x02 | Signal routine cancellation |
| `RequestResults()` | 0x03 | Retrieve final routine execution status |
| `CompletionPercentage()` | *(optional)* | Report 0–100 progress — tester tools display this as a progress indicator |

---

### 7.5 Generic Service
* **Header:** `score/mw/diag/uds/generic_service.h`
* **Usage:** Use `GenericService` (or `SimpleGenericService`) for proprietary or vendor-specific service IDs not covered by standard interfaces. Override `HandleMessage(ByteView)`.

---

### 7.6 Serialization API
"""The serialization layer bridges strongly typed application domain objects with raw byte streams (`ByteView` / `ByteVector`).

#### Base Contracts (`score/mw/diag/uds/serialization_base.h`)
* **`Serializable`**: Abstract interface for outbound serialization. Implementations override `virtual Result<ByteVector> Serialize() const`.
* **`WriteHandler<DataPayload>`**: Interface for handling incoming deserialized write requests via `virtual Result<void> HandleWrite(DataPayload value)`.
* **`RoutineHandler<DataPayload>`**: Interface for routine handling with typed parameters:
  * `Start(optional<DataPayload>)`: Pure virtual; mandatory for all routines.
  * `Stop(optional<DataPayload>)` & `RequestResults(optional<DataPayload>)`: Virtual; default implementation returns `NegativeResponseCode::SubFunctionNotSupported`.
  * `CompletionPercentage()`: Returns `std::optional<uint8_t>` progress.
* **`detail::HasFromBytesFactory<T>`**: Compile-time type trait enforcing that `DataPayload` defines a static deserialization method `static Result<T> FromBytes(ByteView input)`.

#### Adapter Templates (`score/mw/diag/uds/serialization.h`)
* **`SerializedReadDataByIdentifier<DataPayload>`**: Wraps a `Serializable` instance for Service 0x22. Stores a **snapshot copy** created at construction time.
* **`SerializedWriteDataByIdentifier<DataPayload, HandlerImpl>`**: Wraps a `WriteHandler<DataPayload>` for Service 0x2E. Uses `DataPayload::FromBytes()` to parse raw UDS input and forwards parsed structs to `HandleWrite()`.
* **`SerializedGenericDataIdentifier<DataPayload, WriteHandlerImpl>`**: Combines 0x22 and 0x2E. Reads from an owned `Serializable` snapshot; writes are deserialized and passed to `HandleWrite()`.
* **`SerializedRoutineControl<DataPayload, HandlerImpl>`**: Wraps a `RoutineHandler<DataPayload>` for Service 0x31. Deserializes optional request payloads, executes routine subfunctions, and serializes output results automatically.
* **`DeserializeRequest<RequestPayload, Callable>(ByteView, Callable&&)`**: Helper function that parses input via `FromBytes` and passes it to a callback function. Parse errors return `NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat`."""

---

## 8. DTC API Usage

DTC interfaces live in `score/mw/diag/dtc/`. The `DtcBuilder` object is **provided by the diagnostic middleware runtime** via dependency injection — user applications never construct them directly.

### 8.1 DTC Interface & Status Reporting

The `score::mw::diag::dtc::DTC` interface represents a configured DTC instance. Call `Report()` each cycle to convey healthy or faulty outcomes.

```cpp
#include "score/mw/diag/dtc/dtc.h"

using namespace score::mw::diag::dtc;

void PerformMonitoringCycle(DTC& dtc_handle)
{
    // Evaluate monitored signal
    if (ReadVoltageSensor() > 14.5)
    {
        dtc_handle.Report(Status::kFailed);
    }
    else
    {
        dtc_handle.Report(Status::kPassed);
    }
}
```

#### Enums & Supporting Types

#### `DtcStatus`
Outcome of a single cycle.

| Value | Meaning |
| :--- | :--- |
| `Status::kPassed` | Signal within acceptable range — no fault |
| `Status::kFailed` | Signal outside acceptable range — fault detected |

#### `DtcInitReason`
The runtime invokes your `OnInit` callback to tell you **why** the monitor is being reset. Always clear your internal debouncing state on this callback.

| Value | Meaning |
| :--- | :--- |
| `InitReason::kRestart` | ECU power-on or warm reset |
| `InitReason::kClear` | Tester sent ClearDiagnosticInformation |
| `InitReason::kReenabled` | DTC monitoring re-enabled after an enable-condition change |
| `InitReason::kStorageReenabled` | DTC storage re-enabled after a storage-condition change |

#### `ClearBehaviour`
| Value | Meaning |
| :--- | :--- |
| `ClearBehaviour::kClearable` | (Default) Tester may clear this DTC via ClearDiagnosticInformation |
| `ClearBehaviour::kNotClearable` | Tester clear requests are ignored for this DTC |
| `ClearBehaviour::kReenterAfterCleared` | DTC re-enters storage immediately after a tester clear |

#### `DtcFormatType`
Encoding type requested via `GetNumber(FormatType)`

| Value | Meaning |
| :--- | :--- |
| `FormatType::kObd` | OBD-II (J1979) |
| `FormatType::kUds` | ISO 14229-1 (UDS) |
| `FormatType::kJ1939` | SAE J1939 |


#### `Lifecycle Reset Callbacks`
Register an OnInit callback to reset local debouncing or state counters whenever the runtime re-initializes DTC storage:

```cpp
dtc_handle->OnInit([](score::mw::diag::dtc::InitReason reason) {
    // Reset application debouncer or internal counters on clear/restart
    ResetInternalFaultCounters();
});
```

---

### 8.2 DTC Builder & Strongly Typed Identifiers
DTC instances are built using `score::mw::diag::dtc::Builder`. `DtcBuilder` provides a fluent API for step-by-step DTC configuration — useful when configuration is built conditionally or from multiple sources.

Chain `.WithMonitor()` → `.WithEvent()` → `.WithClearCondition()` → `.ConfigureDebouncing()` → `.Build()`. Call `Build()` exactly once; the builder is consumed afterwards.

To prevent argument-swapping errors, parameters rely on strong tag types: `MonitorIdentifier`, `EventIdentifier`, and `ConditionIdentifier`.

```cpp
#include "score/mw/diag/dtc/builder.h"

std::unique_ptr<score::mw::diag::dtc::DTC> CreateVoltageDtc(score::mw::diag::dtc::Builder& builder)
{
    using namespace score::mw::diag::dtc;

    return builder
        .WithMonitor(MonitorIdentifier{"mon/voltage_sensor"})
        .WithEvent(EventIdentifier{"evt/voltage_out_of_range"})
        .WithClearCondition(ConditionIdentifier{"cond/ignition_on"})
        .ConfigureClearBehaviour(ClearBehaviour::kClearable)
        .ConfigureDebouncing(Debounce::TimeBased{
            std::chrono::milliseconds{200},  // failed_duration
            std::chrono::milliseconds{100}   // passed_duration
        })
        .Build();
}
```

---

### 8.3 Debouncing Configurations
Debouncing is managed via `score::mw::diag::dtc::Debounce` holding one of two algorithms, or default-constructed for pass-through behavior.

* **Time-based (`Debounce::TimeBased`):** Signal must continuously fail/pass for configured durations (`failed_ms`, `passed_ms`) before the runtime qualifies the DTC.

| Field | Description |
| :--- | :--- |
| `failed_ms` | Milliseconds of continuous failure before the DTC qualifies as Failed |
| `passed_ms` | Milliseconds of continuous passing before the DTC qualifies as Passed |

```cpp
score::mw::diag::dtc::Debounce::TimeBased time_debounce{
    std::chrono::milliseconds{500}, // failed_duration
    std::chrono::milliseconds{200}  // passed_duration
};
builder.ConfigureDebouncing(Debounce{time_debounce});
```
* **Counter-based (`Debounce::CounterBased`):** The runtime maintains an internal counter — incremented on `kFailed` and decremented on `kPassed` based on step sizes and thresholds.

| Field | Description |
| :--- | :--- |
| `failed_threshold` / `passed_threshold` | Counter thresholds to qualify as Failed / Passed |
| `failed_stepsize` / `passed_stepsize` | Counter increment/decrement per report |
| `use_jump_to_failed` / `failed_jump_value` | Optional counter jump on the first `kFailed` report |

```cpp
score::mw::diag::dtc::Debounce::CounterBased counter_debounce{
    .failed_threshold = 10,
    .passed_threshold = -10,
    .failed_stepsize = 1,
    .passed_stepsize = 1,
    .failed_jump_value = 5,
    .passed_jump_value = -5,
    .use_jump_to_failed = true,
    .use_jump_to_passed = false
};
builder.ConfigureDebouncing(Debounce{counter_debounce});
```

#### Pass-Through (No Debouncing)
Default-constructing Debounce{} or calling builder.ConfigureDebouncing(Debounce{}) sets pass-through mode, forwarding every Report() call directly.

---

## 9. SOVD API Usage (TODO)

> **TODO:** This section will be documented once SOVD (ISO 17978-3) REST/HTTP data resources and operation adapters are finalized.
>
> Planned Coverage:
> - Mapping legacy UDS DIDs / Routine Controls to SOVD resources (`/drivers/v1/dids`, `/operations/v1/routines`).
> - JSON payload binding helpers for SOVD HTTP clients.

---

## 10. Error Handling & Negative Response Codes

All error return values use `score::mw::diag::uds::NegativeResponseCode` (ISO 14229-1:2020, Table A.1).

### Standard UDS NRC Summary

| NRC | Value | When to Use |
| :--- | :--- | :--- |
| `GeneralReject` | 0x10 | Generic failure with no more specific code |
| `ServiceNotSupported` | 0x11 | The entire service SID is not supported |
| `SubFunctionNotSupported` | 0x12 | The specific sub-function byte is not implemented |
| `IncorrectMessageLengthOrInvalidFormat` | 0x13 | Payload size or structure is wrong |
| `ResponseTooLong` | 0x14 | Response would exceed the transport layer limit |
| `ConditionsNotCorrect` | 0x22 | Preconditions not met (e.g., engine running, wrong session) |
| `RequestOutOfRange` | 0x31 | DID/routine not supported or value out of valid range |
| `SecurityAccessDenied` | 0x33 | Tester not unlocked for this operation |
| `GeneralProgrammingFailure` | 0x72 | NVM write or hardware operation failed |

When an operation cannot be completed, handlers return an unexpected `NegativeResponseCode`. The runtime translates these into standard UDS negative responses (`0x7F <ServiceId> <NRC>`):
Here is the data transcribed into a clean, easy-to-copy Markdown table:

### OEM-Specific Ranged NRCs (RangedNrc)

For vehicle-manufacturer-specific conditions in the range 0xF0–0xFE, use VehicleManufacturerSpecificCNC:

```cpp
#include "score/mw/diag/uds/negative_response_code.h"

using score::mw::diag::uds::VehicleManufacturerSpecificCNC;

// 1. Compile-time verified construction
constexpr auto nrc = VehicleManufacturerSpecificCNC::FromValue<0xF2>();

// 2. Runtime construction with bounds check
auto dynamic_nrc = VehicleManufacturerSpecificCNC::FromValue(0xF5);
if (!dynamic_nrc.has_value())
{
    return score::cpp::make_unexpected(score::mw::diag::uds::NegativeResponseCode::ConditionsNotCorrect);
}
return score::cpp::make_unexpected(*dynamic_nrc);
```

---

### Common Failure Scenarios Matrix

| Failure Scenario | Applicable Condition | UDS NRC Code |
| :--- | :--- | :--- |
| **Invalid Payload Size / Format** | `input.size()` does not match expected structure length | `0x13` (`IncorrectMessageLengthOrInvalidFormat`) |
| **Unsupported / Unregistered DID** | Requested DID key is not found in registered collection | `0x31` (`RequestOutOfRange`) |
| **Unsupported Routine** | Requested Routine ID is not registered | `0x31` (`RequestOutOfRange`) |
| **Preconditions Not Satisfied** | Diagnostic session level low, or engine running state invalid | `0x22` (`ConditionsNotCorrect`) |
| **Security Access Required** | Operation requires an unlocked security seed/key state | `0x33` (`SecurityAccessDenied`) |
| **Hardware / NVM Write Failure** | Internal persistent memory write failed | `0x72` (`GeneralProgrammingFailure`) |
| **Duplicate Builder Identifier** | Builder detected duplicate registration keys in `Build()` | `0x22` (`ConditionsNotCorrect` error returned at build time) |
| **Manufacturer-Specific NRCs** | For OEM-specific conditions, use `VehicleManufacturerSpecificCNC::from(uint8_t)` | Value in `[0xF0, 0xFE]` |

---

## 11. Complete Lifecycle & Sequence Flows

Detailed diagrams live in the `diagrams/` directory:
- **UDS Flows:** [diagrams/uds_flows.md](diagrams/uds_flows.md)
- **DTC Lifecycle:** [diagrams/dtc_lifecycle.md](diagrams/dtc_lifecycle.md)

### Diagnostic Handler Lifecycle & ServiceRegistrar Handshake

```text
User Application                  Builder                  Collection              ServiceRegistrar (Runtime)
        │                             │                         │                               │
        │─── Register Handlers ──────>│                         │                               │
        │─── Build() ────────────────>│                         │                               │
        │                             │─── Transfer Ownership ─>│                               │
        │<── Return Collection ───────│                         │                               │
        │                                                       │                               │
        │─── Pass unique_ptr<DiagnosticServicesCollection> ─────────────────────────────────────>│
        │                                                                                       │─── Expose Endpoints
```

### UDS Request/Response Interaction Sequence

```text
 Tester / Client             Diagnostic Runtime            ServiceRegistrar          Application Handler
        │                            │                            │                            │
        │─── 0x22 F190 Request ─────>│                            │                            │
        │                            │─── Lookup DID "F190" ─────>│                            │
        │                            │                            │─── Read() ────────────────>│
        │                            │                            │<── Result<ByteVector> ─────│
        │<── 0x62 F190 [Payload] ────│                            │                            │
        │                            │                            │                            │
        │─── 0x2E F191 [Invalid] ───>│                            │                            │
        │                            │─── Write(ByteView) ────────────────────────────────────>│
        │                            │<── Err(IncorrectMessageLengthOrInvalidFormat) ──────────│
        │<── 0x7F 2E 13 (NRC) ───────│                            │                            │
```

### 11.1 RDBI → Positive Response
Tester sends `0x22 <DID>` → Runtime calls `Read()` → `Ok(ByteVector)` → Runtime sends `0x62 <DID> <data>`.

### 11.2 WDBI → NRC
Tester sends `0x2E <DID> <payload>` → Runtime calls `Write(ByteView)` → `Err(NRC)` → Runtime sends `0x7F 0x2E <NRC>`.

### 11.3 RoutineControl — Start / Async / Results
Tester sends `0x31 0x01 <ID>` → Runtime calls `Start()` → `Ok(StartRoutine{reply, result_provider})` → Runtime replies immediately with `reply`. Later, Runtime invokes `result_provider()` asynchronously; tester retrieves final result via `0x31 0x03 <ID>`.

### 11.4 DTC Lifecycle
`OnInit` callback registered → Runtime fires `kRestart` → app resets debounce state → app calls `Report(kFailed)` every cycle → debounce threshold reached → DTC stored → tester reads via `0x19` → tester clears via `0x14` → Runtime fires `kClear` → app resets debounce state.

---

## 12. Best Practices

### Validation
- Always validate `input.size()` before accessing bytes — return `IncorrectMessageLengthOrInvalidFormat` if the size is wrong.
- Validate value ranges before committing any write — return `RequestOutOfRange` for out-of-bound values.
- Do not throw exceptions inside interface implementations; always return errors via `Result`.

### DTC Reporting
- Call `Report()` **every** monitoring cycle, not only when a fault is detected. The runtime's debouncer needs both `kPassed` and `kFailed` reports to track transitions correctly.
- Always register an `OnInit` callback and reset your internal debouncing state inside it.
- Use `ClearBehaviour::kNotClearablei` only for safety-critical DTCs that must survive a tester clear.
- Use `ClearBehaviour::kReenterAfterCleared` only when the DTC must immediately re-report after a clear (e.g., a permanent fault).

### Thread Safety
- The concrete implementations behind these interfaces are provided by the platform runtime. Consult your platform documentation for threading guarantees.
- Do not share a single `score::mw::diag::dtc::DTC` instance across multiple threads without external synchronization.

---

## 13. Key Headers & API Reference

| Header | Description |
| :--- | :--- |
| `score/mw/diag/byte_types.h` | `ByteVector` (owning) and `ByteView` (non-owning span) under `score::mw::diag` |
| `score/mw/diag/diag_result.h` | `Result<T>` type alias under score::mw::diag::uds (`score::Result<T>`)|
| `score/mw/diag/uds/negative_response_code.h` | `NegativeResponseCode` enum (ISO 14229-1:2020, Table A.1) and `RangedNrc<>` template |
| `score/mw/diag/uds/read_data_by_identifier.h` | Service 0x22 interface (`ReadDataByIdentifier`, `SimpleReadDataByIdentifier`) |
| `score/mw/diag/uds/write_data_by_identifier.h` | Service 0x2E interface (`WriteDataByIdentifier`, `SimpleWriteDataByIdentifier`) |
| `score/mw/diag/uds/generic_data_identifier.h` | Combined read+write DID interface |
| `score/mw/diag/uds/routine_control.h` | Service 0x31 interface (`RoutineControl`, `SimpleRoutineControl`) |
| `score/mw/diag/uds/generic_service.h` | Raw vendor-specific service interface |
| `score/mw/diag/uds/serialization_base.h` | Abstract interfaces (`Serializable`, `WriteHandler<T>`, `RoutineHandler<T>`) |
| `score/mw/diag/uds/serialization.h` | Concrete adapter templates (`SerializedReadDataByIdentifier`,`SerializedWriteDataByIdentifier`, `SerializedGenericDataIdentifier`,` SerializedRoutineControl`) |
| `score/mw/diag/uds/diagnostic_job_collection.h` | Base lifetime handle `DiagnosticJobCollection` |
| `score/mw/diag/uds/diagnostic_services_collection_builder.h` | Fluent builder `DiagnosticServicesCollectionBuilder` and passive bundle container `DiagnosticServicesCollection` |
| `score/mw/diag/dtc/dtc.h` | DTC interface (`DTC`), status, init reason, and format enums |
| `score/mw/diag/dtc/builder.h` | Fluent `Builder` interface for DTC construction |
| `score/mw/diag/dtc/debounce.h` | `Debounce` configuration holding `TimeBased` or `CounterBased` algorithms |
| `score/mw/diag/dtc/identifier.h` | Strong identifier types (`MonitorIdentifier`, `EventIdentifier`, `ConditionIdentifier`) |

---

## 14. Diagrams

All diagrams live in the [`diagrams/`](diagrams/) folder, split by API area and aspect.
Each file is colour-coded: **blue** for UDS, **amber/green** for DTC.

| Diagram File | Content | Description |
| :--- | :--- | :--- |
| [diagrams/uds_interfaces.md](diagrams/uds_interfaces.md) | Class diagram | All UDS interfaces, inheritance and NRC error types |
| [diagrams/uds_flows.md](diagrams/uds_flows.md) | Sequence diagrams | RDBI, WDBI, RoutineControl and generic service decision flows |
| [diagrams/dtc_interfaces.md](diagrams/dtc_interfaces.md) | Class diagram | `Builder`, `DTC`, `Debounce`, `Identifier` types |
| [diagrams/dtc_lifecycle.md](diagrams/dtc_lifecycle.md) | Sequence diagrams | Full DTC monitoring, debouncing and lifecycle callbacks |
