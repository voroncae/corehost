#pragma once

#include <Windows.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <winrt/base.h>
#include "utility/log.hpp"
#include "win32/event.hpp"
#include "color_ps.hpp"
#include "text_ps.hpp"
#include "text_vs.hpp"
#include "d3d12_result.hpp"
#include "d3d12_composition_layers.hpp"
#include "d3d12_pipeline_cache.hpp"
#include "d3d12_quad_types.hpp"
#include "d3d12_text_quad_batch.hpp"
#include "d3d12_image_cache.hpp"
#include "d3d12_text_texture_cache.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <flat_map>
#include <span>
#include <vector>


namespace corehost::d3d12ui
{

// Header-only owner of the top-level window's D3D12 device and composition
// swapchain. The renderer is stored directly in the window host; it is never
// heap allocated.
class d3d12_window_renderer final
{
  public:
    d3d12_window_renderer() = default;

    explicit d3d12_window_renderer(HWND window)
    {
        initialize(window);
    }

    ~d3d12_window_renderer()
    {
        reset();
    }

    d3d12_window_renderer(const d3d12_window_renderer &) = delete;
    d3d12_window_renderer &operator=(const d3d12_window_renderer &) = delete;

    device_result initialize(HWND window)
    {
        assert(window != nullptr);
        assert(!initialized_);

        window_ = window;
        fence_event_ = win32::event{win32::create_tag, false, false};

        RECT client{};
        if (::GetClientRect(window_, &client) == FALSE)
        {
            winrt::throw_last_error();
        }
        width_ = static_cast<UINT>(client.right - client.left);
        height_ = static_cast<UINT>(client.bottom - client.top);

        if (const auto result = create_device(); result != device_result::success) return result;
        if (const auto result = create_text_pipeline(); result != device_result::success) return result;
        if (const auto result = create_swapchain(); result != device_result::success) return result;
        initialized_ = true;
        return device_result::success;
    }

    void reset() noexcept
    {
        initialized_ = false;
        command_list_ = {};
        allocator_ = {};
        fence_ = {};
        text_batch_.reset();
        queue_ = {};
        device_ = {};
        fence_event_.clear();
        width_ = 0;
        height_ = 0;
    }

    [[nodiscard]] bool initialized() const noexcept
    {
        return initialized_;
    }

    [[nodiscard]] bool device_lost() const noexcept
    {
        return device_ != nullptr && device_->GetDeviceRemovedReason() != S_OK;
    }

    device_result set_text_texture(std::span<const std::uint8_t> alpha, UINT width, UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        if (const auto result = wait_for_gpu(); result != device_result::success) return result;
        if (const auto result = text_textures_.upload_text(device_.get(), allocator_.get(), command_list_.get(),
                                                           queue_.get(), pipelines_, alpha, width, height,
                                                           [this] { return wait_for_gpu(); });
            result != device_result::success)
        {
            return result;
        }
        return wait_for_gpu();
    }

    device_result set_color_text_texture(std::span<const std::uint8_t> rgba, UINT width, UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        if (const auto result = wait_for_gpu(); result != device_result::success) return result;
        if (const auto result = text_textures_.upload_color(device_.get(), allocator_.get(), command_list_.get(),
                                                            queue_.get(), pipelines_, rgba, width, height,
                                                            [this] { return wait_for_gpu(); });
            result != device_result::success)
        {
            return result;
        }
        return wait_for_gpu();
    }

    void set_clear_color(float r, float g, float b, float a) noexcept
    {
        clear_color_[0] = r;
        clear_color_[1] = g;
        clear_color_[2] = b;
        clear_color_[3] = a;
    }

    void set_present_dirty_rect(const RECT &rect) noexcept
    {
        dirty_rect_ = rect;
        has_dirty_rect_ = true;
    }

    void set_text_quads(std::span<const text_quad> quads)
    {
        text_batch_.set_text(quads);
    }

    void set_color_text_quads(std::span<const text_quad> quads)
    {
        text_batch_.set_color(quads);
    }

    void set_image_quads(std::span<const image_quad> quads)
    {
        images_.set_quads(quads);
    }

    device_result set_image_texture(std::uint32_t texture_id, std::span<const std::uint8_t> rgba, UINT width, UINT height)
    {
        if (!initialized_)
        {
            return device_result::failed;
        }
        if (const auto result = wait_for_gpu(); result != device_result::success) return result;
        if (const auto result = images_.upload(device_.get(), allocator_.get(), command_list_.get(), queue_.get(),
                                               texture_id, rgba, width, height,
                                               [this] { return wait_for_gpu(); });
            result != device_result::success)
        {
            return result;
        }
        return wait_for_gpu();
    }

    void remove_image_texture(std::uint32_t texture_id)
    {
        images_.remove(texture_id);
    }

    void set_text_correction(float grayscale_enhanced_contrast, const std::array<float, 4> &gamma_ratios) noexcept
    {
        grayscale_enhanced_contrast_ = grayscale_enhanced_contrast;
        gamma_ratios_ = gamma_ratios;
    }

    device_result resize(UINT width, UINT height)
    {
        if (!initialized_ || width == 0 || height == 0 || (width == width_ && height == height_))
        {
            return device_result::success;
        }

        width_ = width;
        height_ = height;
        if (const auto result = wait_for_gpu(); result != device_result::success) return result;
        if (const auto result = layers_.resize(width_, height_); result != device_result::success) return result;
        (void)render();
        return device_result::success;
    }

    void set_overlay_text_quads(std::span<const text_quad> quads)
    {
        text_batch_.set_overlay(quads);
    }

    device_result render_overlay()
    {
        if (!initialized_ || !allocator_ || !command_list_)
        {
            return device_result::success;
        }
        if (const auto result = wait_for_gpu(); result != device_result::success) return result;
        if (const auto result = check_result(allocator_->Reset()); result != device_result::success) return result;
        if (const auto result = check_result(command_list_->Reset(allocator_.get(), nullptr));
            result != device_result::success) return result;

        UINT index{};
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        if (const auto result = layers_.begin_frame(true, command_list_.get(), rtv, index);
            result != device_result::success) return result;
        const float transparent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        command_list_->ClearRenderTargetView(rtv, transparent, 0, nullptr);

        {            D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f,
                                    1.0f};
            D3D12_RECT scissor{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
            command_list_->RSSetViewports(1, &viewport);
            command_list_->RSSetScissorRects(1, &scissor);
            command_list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            text_batch_.draw_overlay(command_list_.get(), width_, height_, pipelines_,
                                     grayscale_enhanced_contrast_, gamma_ratios_);
        }

        layers_.end_frame(true, command_list_.get(), index);
        if (const auto result = check_result(command_list_->Close()); result != device_result::success) return result;
        ID3D12CommandList *lists[] = {command_list_.get()};
        queue_->ExecuteCommandLists(1, lists);
        if (const auto result = layers_.present(true, index, nullptr); result != device_result::success) return result;
        return device_result::success;
    }
    device_result render()
    {
        if (!initialized_)
        {
            return device_result::success;
        }

        if (const auto result = wait_for_gpu(); result != device_result::success) return result;
        if (const auto result = check_result(allocator_->Reset()); result != device_result::success) return result;
        if (const auto result = check_result(command_list_->Reset(allocator_.get(), nullptr));
            result != device_result::success) return result;

        UINT index{};
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        if (const auto result = layers_.begin_frame(false, command_list_.get(), rtv, index);
            result != device_result::success) return result;
        command_list_->ClearRenderTargetView(rtv, clear_color_, 0, nullptr);

        {            D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
            D3D12_RECT scissor{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
            command_list_->RSSetViewports(1, &viewport);
            command_list_->RSSetScissorRects(1, &scissor);
            command_list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            text_batch_.draw_text(command_list_.get(), width_, height_, pipelines_,
                                  grayscale_enhanced_contrast_, gamma_ratios_);
        }

        {            D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
            D3D12_RECT scissor{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
            command_list_->RSSetViewports(1, &viewport);
            command_list_->RSSetScissorRects(1, &scissor);
            command_list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            text_batch_.draw_color(command_list_.get(), width_, height_, pipelines_,
                                   grayscale_enhanced_contrast_, gamma_ratios_);
        }

        {
            D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
            D3D12_RECT scissor{0, 0, static_cast<LONG>(width_), static_cast<LONG>(height_)};
            command_list_->RSSetViewports(1, &viewport);
            command_list_->RSSetScissorRects(1, &scissor);
            command_list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
            images_.draw(command_list_.get(), width_, height_, pipelines_, grayscale_enhanced_contrast_,
                         gamma_ratios_);
        }

        layers_.end_frame(false, command_list_.get(), index);
        if (const auto result = check_result(command_list_->Close()); result != device_result::success) return result;
        ID3D12CommandList *lists[] = {command_list_.get()};
        queue_->ExecuteCommandLists(1, lists);
        RECT dirty_rect = dirty_rect_;
        const bool use_dirty_rect = present_dirty_supported_ && has_dirty_rect_ && dirty_rect.left < dirty_rect.right &&
                                    dirty_rect.top < dirty_rect.bottom;
        if (const auto result = layers_.present(false, index, use_dirty_rect ? &dirty_rect : nullptr);
            result != device_result::success)
        {
            return result;
        }
        has_dirty_rect_ = false;
        return device_result::success;
    }

  private:


    device_result check_result(HRESULT result)
    {
        if (SUCCEEDED(result))
        {
            return device_result::success;
        }
        const auto classified = classify_result(result);
        if (classified == device_result::device_lost)
        {
            return device_result::device_lost;
        }
        winrt::throw_hresult(result);
    }
    device_result create_device()
    {
        if (const auto check_value = check_result((::D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(device_.put())))); check_value != device_result::success) { return check_value; }

        D3D12_COMMAND_QUEUE_DESC queue_desc{};
        queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (const auto check_value = check_result((device_->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(queue_.put())))); check_value != device_result::success) { return check_value; }

        if (const auto check_value = check_result((
            device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(allocator_.put())))); check_value != device_result::success) { return check_value; }
        if (const auto check_value = check_result((device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator_.get(), nullptr,
                                                        IID_PPV_ARGS(command_list_.put())))); check_value != device_result::success) { return check_value; }
        if (const auto check_value = check_result((command_list_->Close())); check_value != device_result::success) { return check_value; }

        if (const auto check_value = check_result((device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.put())))); check_value != device_result::success) { return check_value; }
    }

    device_result create_text_pipeline()
    {
        return pipelines_.initialize(device_.get());
    }

    device_result create_swapchain()
    {
        return layers_.initialize(window_, device_.get(), queue_.get());
    }

    device_result wait_for_gpu()
    {
        if (!fence_ || !queue_)
        {
            return device_result::success;
        }

        const auto value = ++fence_value_;
        if (const auto result = check_result(queue_->Signal(fence_.get(), value)); result != device_result::success)
        {
            return result;
        }
        if (fence_->GetCompletedValue() < value)
        {
            if (const auto result = check_result(fence_->SetEventOnCompletion(value, fence_event_.get()));
                result != device_result::success)
            {
                return result;
            }
            fence_event_.wait();
        }
        return device_result::success;
    }

    HWND window_{};
    UINT width_{};
    UINT height_{};
    bool initialized_{};
    RECT dirty_rect_{};
    bool has_dirty_rect_{};
    bool present_dirty_supported_{true};


    winrt::com_ptr<ID3D12Device> device_;
    winrt::com_ptr<ID3D12CommandQueue> queue_;

    d3d12_composition_layers layers_;
    d3d12_text_quad_batch text_batch_;
    d3d12_image_cache images_;
    d3d12_text_texture_cache text_textures_;
    d3d12_pipeline_cache pipelines_;












    winrt::com_ptr<ID3D12CommandAllocator> allocator_;
    winrt::com_ptr<ID3D12GraphicsCommandList> command_list_;
    winrt::com_ptr<ID3D12Fence> fence_;






    float clear_color_[4]{0.015f, 0.015f, 0.02f, 1.0f};
    float grayscale_enhanced_contrast_{};
    std::array<float, 4> gamma_ratios_{};


    win32::event fence_event_;
    std::uint64_t fence_value_{};

};

} // namespace corehost::d3d12ui
