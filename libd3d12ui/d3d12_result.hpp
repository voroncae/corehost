#pragma once

#include <Windows.h>
#include <dxgi.h>
#include <winrt/base.h>

namespace corehost::d3d12ui
{
enum class device_result : unsigned char
{
    success,
    device_lost,
    failed,
};

[[nodiscard]] inline device_result classify_result(HRESULT result) noexcept
{
    if (SUCCEEDED(result))
    {
        return device_result::success;
    }
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
        result == DXGI_ERROR_DEVICE_HUNG || result == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
    {
        return device_result::device_lost;
    }
    return device_result::failed;
}

[[nodiscard]] inline device_result checked_result(HRESULT result)
{
    const auto classified = classify_result(result);
    if (classified == device_result::failed)
    {
        winrt::throw_hresult(result);
    }
    return classified;
}
} // namespace corehost::d3d12ui
