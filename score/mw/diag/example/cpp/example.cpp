/********************************************************************************
 * Copyright (c) 2026 Contributors to the Eclipse Foundation
 *
 * See the NOTICE file(s) distributed with this work for additional
 * information regarding copyright ownership.
 *
 * This program and the accompanying materials are made available under the
 * terms of the Apache License Version 2.0 which is available at
 * https://www.apache.org/licenses/LICENSE-2.0
 *
 * SPDX-License-Identifier: Apache-2.0
 ********************************************************************************/

/// @file example.cpp
/// @brief Compilable C++ examples for the score::mw::diag API.
///
/// Every class and function below is compiled by Bazel — if the API changes
/// and the examples drift, the build breaks immediately.
///
/// Coverage:
///   UDS  — SimpleReadDataByIdentifier, SimpleWriteDataByIdentifier,
///          SimpleGenericDataIdentifier, SimpleRoutineControl, SimpleGenericService,
///          SerializedGenericDataIdentifier, DiagnosticServicesCollectionBuilder
///   DTC  — DTC, Builder, Debounce, Strong Identifiers

#include "score/mw/diag/byte_types.h"
#include "score/mw/diag/diag_result.h"
#include "score/mw/diag/dtc/builder.h"
#include "score/mw/diag/dtc/debounce.h"
#include "score/mw/diag/dtc/dtc.h"
#include "score/mw/diag/dtc/identifier.h"
#include "score/mw/diag/uds/diagnostic_services_collection_builder.h"
#include "score/mw/diag/uds/generic_data_identifier.h"
#include "score/mw/diag/uds/generic_service.h"
#include "score/mw/diag/uds/negative_response_code.h"
#include "score/mw/diag/uds/read_data_by_identifier.h"
#include "score/mw/diag/uds/routine_control.h"
#include "score/mw/diag/uds/serialization.h"
#include "score/mw/diag/uds/serialization_base.h"
#include "score/mw/diag/uds/write_data_by_identifier.h"
#include "score/result/result.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

using namespace score::mw::diag;
using namespace score::mw::diag::uds;

// ============================================================================
// UDS — ReadDataByIdentifier (Service 0x22)
// ============================================================================

/// Reports vehicle speed as a big-endian uint16 (2 bytes).
class VehicleSpeedDid final : public SimpleReadDataByIdentifier
{
  public:
    [[nodiscard]] Result<ByteVector> Read() override
    {
        if (!ecu_awake_)
        {
            // Tester receives: 0x7F 0x22 0x22
            return score::cpp::make_unexpected(NegativeResponseCode::ConditionsNotCorrect);
        }

        const std::uint16_t speed_kmh = read_speed_from_sensor();
        return ByteVector{
            static_cast<std::byte>((speed_kmh >> 8U) & 0xFFU),
            static_cast<std::byte>(speed_kmh & 0xFFU)
        };
        // Runtime sends: 0x62 <DID_HI> <DID_LO> <byte0> <byte1>
    }

  private:
    bool ecu_awake_{true};

    static std::uint16_t read_speed_from_sensor() { return 80U; }
};

// ============================================================================
// UDS — WriteDataByIdentifier (Service 0x2E)
// ============================================================================

/// Accepts a 4-byte big-endian odometer value and stores it.
class OdometerDid final : public SimpleWriteDataByIdentifier
{
  public:
    [[nodiscard]] Result<void> Write(ByteView input) override
    {
        if (input.size() != 4U)
        {
            // Tester receives: 0x7F 0x2E 0x13
            return score::cpp::make_unexpected(
                NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat);
        }

        const std::uint32_t km =
            (static_cast<std::uint32_t>(input[0]) << 24U) |
            (static_cast<std::uint32_t>(input[1]) << 16U) |
            (static_cast<std::uint32_t>(input[2]) << 8U)  |
             static_cast<std::uint32_t>(input[3]);

        if (!store_to_nvm(km))
        {
            // Tester receives: 0x7F 0x2E 0x72
            return score::cpp::make_unexpected(NegativeResponseCode::GeneralProgrammingFailure);
        }

        return {};  // positive response: 0x6E <DID_HI> <DID_LO>
    }

  private:
    std::uint32_t stored_km_{0U};

    bool store_to_nvm(std::uint32_t km)
    {
        stored_km_ = km;
        return true;
    }
};

// ============================================================================
// UDS — GenericDataIdentifier (Service 0x22 + 0x2E on the same DID)
// ============================================================================

/// Configuration DID: readable and writable via the same DID number.
class ConfigurationDid final : public SimpleGenericDataIdentifier
{
  public:
    [[nodiscard]] Result<ByteVector> Read() override
    {
        return ByteVector{
            static_cast<std::byte>(mode_),
            static_cast<std::byte>(flags_)
        };
    }

    [[nodiscard]] Result<void> Write(ByteView input) override
    {
        if (input.size() < 2U)
        {
            return score::cpp::make_unexpected(
                NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat);
        }
        mode_  = static_cast<std::uint8_t>(input[0]);
        flags_ = static_cast<std::uint8_t>(input[1]);
        return {};
    }

  private:
    std::uint8_t mode_{0U};
    std::uint8_t flags_{0U};
};

// ============================================================================
// UDS — RoutineControl (Service 0x31)
// ============================================================================

/// Self-test routine using SimpleRoutineControl adapter.
class SelfTestRoutine final : public SimpleRoutineControl
{
  public:
    // Sub-function 0x01 — Start
    [[nodiscard]] Result<ByteVector> Start(ByteView /*input*/) override
    {
        if (engine_running_)
        {
            // Tester receives: 0x7F 0x31 0x22
            return score::cpp::make_unexpected(NegativeResponseCode::ConditionsNotCorrect);
        }

        // Immediate positive reply byte array
        return ByteVector{std::byte{0x01}};
    }

    // Sub-function 0x02 — Stop
    [[nodiscard]] Result<ByteVector> Stop(ByteView /*input*/) override
    {
        abort_.store(true);
        return ByteVector{};
    }

    // Sub-function 0x03 — RequestResults
    [[nodiscard]] Result<ByteVector> RequestResults(ByteView /*input*/) override
    {
        if (abort_.load())
        {
            return score::cpp::make_unexpected(NegativeResponseCode::ConditionsNotCorrect);
        }
        return ByteVector{std::byte{0x00}}; // 0x00 = PASS
    }

    // Optional progress reporting (0–100)
    [[nodiscard]] std::optional<std::uint8_t> CompletionPercentage() const noexcept override
    {
        return progress_.load();
    }

  private:
    bool engine_running_{false};
    std::atomic<bool> abort_{false};
    std::atomic<std::uint8_t> progress_{100U};
};

// ============================================================================
// UDS — GenericService (vendor-specific SID)
// ============================================================================

/// Proprietary service 0xB2: dispatches on sub-function byte.
class ProprietaryService final : public SimpleGenericService
{
  public:
    [[nodiscard]] Result<ByteVector> HandleMessage(ByteView input) override
    {
        if (input.empty())
        {
            return score::cpp::make_unexpected(
                NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat);
        }

        const auto sub_fn = static_cast<std::uint8_t>(input[0]);
        switch (sub_fn)
        {
            case 0x01U:
                // Echo + status byte
                return ByteVector{input[0], std::byte{0x00}};
            default:
                return score::cpp::make_unexpected(NegativeResponseCode::SubFunctionNotSupported);
        }
    }
};

// ============================================================================
// UDS — Typed Serialization Adapters
// ============================================================================

struct EngineParametersPayload final : public Serializable
{
    std::uint16_t rpm{0U};
    std::uint8_t temp{0U};

    [[nodiscard]] Result<ByteVector> Serialize() const override
    {
        return ByteVector{
            static_cast<std::byte>(rpm >> 8U),
            static_cast<std::byte>(rpm & 0xFFU),
            static_cast<std::byte>(temp)
        };
    }

    static Result<EngineParametersPayload> FromBytes(ByteView input)
    {
        if (input.size() != 3U)
        {
            return score::cpp::make_unexpected(
                NegativeResponseCode::IncorrectMessageLengthOrInvalidFormat);
        }
        std::uint16_t parsed_rpm = (static_cast<std::uint16_t>(input[0]) << 8U) | static_cast<std::uint16_t>(input[1]);
        return EngineParametersPayload{parsed_rpm, static_cast<std::uint8_t>(input[2])};
    }
};

class EngineParametersWriteHandler final : public WriteHandler<EngineParametersPayload>
{
  public:
    Result<void> HandleWrite(EngineParametersPayload payload) override
    {
        static_cast<void>(payload);
        return {};
    }
};

// ============================================================================
// DTC — Monitoring & Building
// ============================================================================

static void example_dtc_monitoring(dtc::DTC& dtc_handle)
{
    using namespace dtc;

    // Register init callback — always reset debouncing state here
    dtc_handle.OnInit([](InitReason /*reason*/) {
        // Reset local application state on clear/restart
    });

    // Report every cycle
    const float voltage = 12.0F;
    const auto status = (voltage < 9.5F || voltage > 16.0F) ? Status::kFailed : Status::kPassed;
    static_cast<void>(dtc_handle.Report(status));

    // Request DTC number
    const auto dtc_num = dtc_handle.GetNumber(FormatType::kUds);
    if (dtc_num.has_value())
    {
        static_cast<void>(dtc_num.value());
    }
}

static std::unique_ptr<dtc::DTC> example_dtc_builder(dtc::Builder& builder)
{
    using namespace dtc;

    return builder
        .WithMonitor(MonitorIdentifier{"mon/brake_pressure"})
        .WithEvent(EventIdentifier{"evt/low_brake_pressure"})
        .WithClearCondition(ConditionIdentifier{"cond/vehicle_stationary"})
        .ConfigureClearBehaviour(ClearBehaviour::kClearable)
        .ConfigureDebouncing(Debounce::TimeBased{
            std::chrono::milliseconds{200},
            std::chrono::milliseconds{100}
        })
        .Build();
}

// ============================================================================
// Service Handler Registration via Builder
// ============================================================================

static Result<std::unique_ptr<DiagnosticServicesCollection>> run_example_registration()
{
    DiagnosticServicesCollectionBuilder builder;

    // 1. Explicit ownership transfer
    builder.WithReadDid("F190", std::make_unique<VehicleSpeedReadHandler>());

    // 2. In-place construction
    builder.WithWriteDid<OdometerDid>("F191");

    // 3. Generic DID registration
    builder.WithDataId<ConfigurationDid>("F192");

    // 4. Routine Control registration
    builder.WithRoutine<SelfTestRoutine>("0301");

    // 5. Generic Service registration
    builder.WithGenericService<ProprietaryService>("B2");

    // 6. Serialized adapter registration
    auto serialized_generic = std::make_unique<
        SerializedGenericDataIdentifier<EngineParametersPayload, EngineParametersWriteHandler>>(
            EngineParametersPayload{800U, 90U},
            EngineParametersWriteHandler{}
    );
    builder.WithDataId("F193", std::move(serialized_generic));

    return builder.Build();
}

// ============================================================================
// Entry Point — Executes and verifies API components
// ============================================================================

int main()
{
    // UDS Handlers
    VehicleSpeedDid  speed_did{};
    OdometerDid      odometer_did{};
    ConfigurationDid config_did{};
    SelfTestRoutine  self_test{};
    ProprietaryService prop_service{};

    // Verify Read
    {
        const auto r = speed_did.Read();
        assert(r.has_value());
        assert(r.value().size() == 2U);
    }

    // Verify Write
    {
        const std::byte payload[4] = {std::byte{0x00}, std::byte{0x01},
                                      std::byte{0x86}, std::byte{0xA0}};
        const ByteView view{payload, 4U};
        const auto r = odometer_did.Write(view);
        assert(r.has_value());
    }

    // Verify Generic DID
    {
        const auto r = config_did.Read();
        assert(r.has_value());
    }

    // Verify Generic Service
    {
        const std::byte payload[1] = {std::byte{0x01}};
        const auto r = prop_service.HandleMessage(ByteView{payload, 1U});
        assert(r.has_value());
    }

    // Verify Registration Workflow
    {
        auto bundle = run_example_registration();
        assert(bundle.has_value());
    }

    // Retain function references to enforce complete compilation
    static_cast<void>(example_dtc_monitoring);
    static_cast<void>(example_dtc_builder);

    return 0;
}
