#pragma once
#include <hksr/runtime/RuntimeDiagnostics.hpp>
namespace hksr::api::detail {
void DispatchRuntimeDiagnostic(const RuntimeDiagnostic&) noexcept;
}
