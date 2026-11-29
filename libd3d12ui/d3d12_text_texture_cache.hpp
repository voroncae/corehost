#pragma once

#include "d3d12_pipeline_cache.hpp"
#include "utility/log.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <winrt/base.h>

#include <cstdint>
#include <cstring>
#include <functional>
#include <span>

namespace corehost::d3d12ui
{
// Uploads and owns the grayscale text atlas and the colored text atlas.
// The upload path is intentionally shared so both formats use the same
// staging-buffer and command-list sequence.
class d3d12_text_texture_cache final
{
  public:
    d3d12_text_texture_cache() = default;
    d3d12_text_texture_cache(const d3d12_text_texture_cache &) = delete;
    d3d12_text_texture_cache &operator=(const d3d12_text_texture_cache &) = delete;

    device_result upload_text(ID3D12Device *device, ID3D12CommandAllocator *allocator,
                              ID3D12GraphicsCommandList *command_list, ID3D12CommandQueue *queue,
                              d3d12_pipeline_cache &pipelines, std::span<const std::uint8_t> alpha,
                              UINT width, UINT height, const std::function<device_result()> &wait)
    {
        if (width == 0 || height == 0 ||
            alpha.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height))
        {
            return device_result::failed;
        }
        const auto result = upload(device, allocator, command_list, queue, DXGI_FORMAT_R8_UNORM, 1, alpha,
                                   width, height, text_texture_, wait);
        if (result != device_result::success)
        {
            return result;
        }
        pipelines.write_text_srv(text_texture_.get());
        text_width_ = width;
        text_height_ = height;
        return device_result::success;
    }

    device_result upload_color(ID3D12Device *device, ID3D12CommandAllocator *allocator,
                               ID3D12GraphicsCommandList *command_list, ID3D12CommandQueue *queue,
                               d3d12_pipeline_cache &pipelines, std::span<const std::uint8_t> rgba,
                               UINT width, UINT height, const std::function<device_result()> &wait)
    {
        if (width == 0 || height == 0 ||
            rgba.size() < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4)
        {
            return device_result::failed;
        }
        const auto result = upload(device, allocator, command_list, queue, DXGI_FORMAT_R8G8B8A8_UNORM, 4,
                                   rgba, width, height, color_texture_, wait);
        if (result != device_result::success)
        {
            return result;
        }
        pipelines.write_color_srv(color_texture_.get());
        color_width_ = width;
        color_height_ = height;
        return device_result::success;
    }

    void reset() noexcept
    {
        text_texture_ = {};
        color_texture_ = {};
        text_width_ = 0;
        text_height_ = 0;
        color_width_ = 0;
        color_height_ = 0;
    }

  private:
    static device_result check_result(HRESULT result)
    {
        const auto classified = classify_result(result);
        if (classified == device_result::failed)
        {
            LOG2("text texture cache fatal hr=%08x", static_cast<unsigned>(result));
            winrt::throw_hresult(result);
        }
        if (classified == device_result::device_lost)
        {
            LOG2("text texture cache device lost hr=%08x", static_cast<unsigned>(result));
        }
        return classified;
    }

    static device_result upload(ID3D12Device *device, ID3D12CommandAllocator *allocator,
                                ID3D12GraphicsCommandList *command_list, ID3D12CommandQueue *queue,
                                DXGI_FORMAT format, UINT pixel_bytes, std::span<const std::uint8_t> pixels,
                                UINT width, UINT height, winrt::com_ptr<ID3D12Resource> &destination,
                                const std::function<device_result()> &wait)
    {
        destination = {};
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = 1;
        desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        if (const auto result = check_result(device->CreateCommittedResource(
                &heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                IID_PPV_ARGS(destination.put())));
            result != device_result::success)
        {
            return result;
        }

        const auto row_bytes = width * pixel_bytes;
        const auto row_pitch = (row_bytes + D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1) &
                               ~(D3D12_TEXTURE_DATA_PITCH_ALIGNMENT - 1);
        const auto upload_size = static_cast<UINT64>(row_pitch) * height;

        D3D12_HEAP_PROPERTIES upload_heap{};
        upload_heap.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC upload_desc{};
        upload_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        upload_desc.Width = upload_size;
        upload_desc.Height = 1;
        upload_desc.DepthOrArraySize = 1;
        upload_desc.MipLevels = 1;
        upload_desc.SampleDesc.Count = 1;
        upload_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        winrt::com_ptr<ID3D12Resource> staging;
        if (const auto result = check_result(device->CreateCommittedResource(
                &upload_heap, D3D12_HEAP_FLAG_NONE, &upload_desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                IID_PPV_ARGS(staging.put())));
            result != device_result::success)
        {
            return result;
        }

        void *mapped{};
        if (const auto result = check_result(staging->Map(0, nullptr, &mapped));
            result != device_result::success)
        {
            return result;
        }
        auto *destination_bytes = static_cast<std::uint8_t *>(mapped);
        for (UINT row = 0; row < height; ++row)
        {
            std::memcpy(destination_bytes + static_cast<std::size_t>(row) * row_pitch,
                        pixels.data() + static_cast<std::size_t>(row) * row_bytes, row_bytes);
        }
        staging->Unmap(0, nullptr);

        if (const auto result = check_result(allocator->Reset()); result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(command_list->Reset(allocator, nullptr));
            result != device_result::success)
        {
            return result;
        }

        D3D12_TEXTURE_COPY_LOCATION destination_location{};
        destination_location.pResource = destination.get();
        destination_location.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination_location.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION source_location{};
        source_location.pResource = staging.get();
        source_location.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source_location.PlacedFootprint.Footprint.Format = format;
        source_location.PlacedFootprint.Footprint.Width = width;
        source_location.PlacedFootprint.Footprint.Height = height;
        source_location.PlacedFootprint.Footprint.Depth = 1;
        source_location.PlacedFootprint.Footprint.RowPitch = row_pitch;
        command_list->CopyTextureRegion(&destination_location, 0, 0, 0, &source_location, nullptr);

        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = destination.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        command_list->ResourceBarrier(1, &barrier);
        if (const auto result = check_result(command_list->Close()); result != device_result::success)
        {
            return result;
        }
        ID3D12CommandList *lists[] = {command_list};
        queue->ExecuteCommandLists(1, lists);
        return wait();
    }

    winrt::com_ptr<ID3D12Resource> text_texture_;
    winrt::com_ptr<ID3D12Resource> color_texture_;
    UINT text_width_{};
    UINT text_height_{};
    UINT color_width_{};
    UINT color_height_{};
};
} // namespace corehost::d3d12ui
