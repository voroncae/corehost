#pragma once

#include "d3d12_result.hpp"

#include <Windows.h>
#include <d3d12.h>
#include <dcomp.h>
#include <dxgi1_6.h>
#include <winrt/base.h>

#include "utility/log.hpp"

#include <array>

namespace corehost::d3d12ui
{
// Owns the composition swap chains, their RTV heaps and the two DComp
// visuals. Drawing remains in the renderer; this class only manages frame
// acquisition, barriers and presentation.
class d3d12_composition_layers final
{
  public:
    d3d12_composition_layers() = default;
    d3d12_composition_layers(const d3d12_composition_layers &) = delete;
    d3d12_composition_layers &operator=(const d3d12_composition_layers &) = delete;

    device_result initialize(HWND window, ID3D12Device *device, ID3D12CommandQueue *queue)
    {
        window_ = window;
        device_.copy_from(device);
        queue_.copy_from(queue);

        winrt::com_ptr<IDXGIFactory2> factory;
        if (const auto result = check_result(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())));
            result != device_result::success)
        {
            return result;
        }

        RECT client{};
        if (::GetClientRect(window_, &client) == FALSE)
        {
            winrt::throw_last_error();
        }
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = static_cast<UINT>(client.right - client.left);
        desc.Height = static_cast<UINT>(client.bottom - client.top);
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

        if (const auto result = create_swapchain(factory.get(), desc, false); result != device_result::success)
        {
            return result;
        }
        if (const auto result = create_swapchain(factory.get(), desc, true); result != device_result::success)
        {
            return result;
        }

        D3D12_DESCRIPTOR_HEAP_DESC heap_desc{};
        heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        heap_desc.NumDescriptors = 2;
        if (const auto result = check_result(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(base_rtv_heap_.put())));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result =
                check_result(device_->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(overlay_rtv_heap_.put())));
            result != device_result::success)
        {
            return result;
        }
        rtv_size_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        if (const auto result = check_result(::DCompositionCreateDevice3(
                nullptr, __uuidof(IDCompositionDevice), dcomp_device_.put_void()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateTargetForHwnd(window_, TRUE, target_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(root_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(base_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(base_visual_->SetContent(base_swapchain_.get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(root_visual_->AddVisual(base_visual_.get(), TRUE, nullptr));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->CreateVisual(overlay_visual_.put()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(overlay_visual_->SetContent(overlay_swapchain_.get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(root_visual_->AddVisual(overlay_visual_.get(), TRUE, nullptr));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(target_->SetRoot(root_visual_.get()));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result = check_result(dcomp_device_->Commit()); result != device_result::success)
        {
            return result;
        }
        return create_rtvs();
    }

    device_result resize(UINT width, UINT height)
    {
        if (!base_swapchain_ || !overlay_swapchain_ || width == 0 || height == 0)
        {
            return device_result::success;
        }
        base_backbuffers_[0] = {};
        base_backbuffers_[1] = {};
        overlay_backbuffers_[0] = {};
        overlay_backbuffers_[1] = {};
        if (const auto result = check_result(base_swapchain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0));
            result != device_result::success)
        {
            return result;
        }
        if (const auto result =
                check_result(overlay_swapchain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0));
            result != device_result::success)
        {
            return result;
        }
        return create_rtvs();
    }

    device_result begin_frame(bool overlay, ID3D12GraphicsCommandList *command_list,
                              D3D12_CPU_DESCRIPTOR_HANDLE &rtv, UINT &index)
    {
        index = (overlay ? overlay_swapchain_ : base_swapchain_)->GetCurrentBackBufferIndex();
        auto &buffer = (overlay ? overlay_backbuffers_ : base_backbuffers_)[index];
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = buffer.get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = (overlay ? overlay_initialized_ : base_initialized_)[index]
                                             ? D3D12_RESOURCE_STATE_PRESENT
                                             : D3D12_RESOURCE_STATE_COMMON;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        command_list->ResourceBarrier(1, &barrier);
        rtv = (overlay ? overlay_rtv_heap_ : base_rtv_heap_)->GetCPUDescriptorHandleForHeapStart();
        rtv.ptr += static_cast<SIZE_T>(index) * rtv_size_;
        return device_result::success;
    }

    void end_frame(bool overlay, ID3D12GraphicsCommandList *command_list, UINT index)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = (overlay ? overlay_backbuffers_ : base_backbuffers_)[index].get();
        barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
        command_list->ResourceBarrier(1, &barrier);
    }

    device_result present(bool overlay, UINT index, const RECT *dirty)
    {
        DXGI_PRESENT_PARAMETERS parameters{};
        RECT dirty_rect{};
        if (!overlay && dirty != nullptr && dirty->left < dirty->right && dirty->top < dirty->bottom)
        {
            dirty_rect = *dirty;
            parameters.DirtyRectsCount = 1;
            parameters.pDirtyRects = &dirty_rect;
        }
        auto swapchain = (overlay ? overlay_swapchain_ : base_swapchain_).get();
        auto result = swapchain->Present1(1, 0, &parameters);
        if (FAILED(result) && parameters.DirtyRectsCount != 0)
        {
            parameters = {};
            result = swapchain->Present1(1, 0, &parameters);
        }
        if (const auto classified = check_result(result); classified != device_result::success)
        {
            return classified;
        }
        (overlay ? overlay_initialized_ : base_initialized_)[index] = true;
        return device_result::success;
    }

    void reset() noexcept
    {
        base_backbuffers_[0] = {};
        base_backbuffers_[1] = {};
        overlay_backbuffers_[0] = {};
        overlay_backbuffers_[1] = {};
        base_rtv_heap_ = {};
        overlay_rtv_heap_ = {};
        base_swapchain_ = {};
        overlay_swapchain_ = {};
        overlay_visual_ = {};
        root_visual_ = {};
        base_visual_ = {};
        target_ = {};
        dcomp_device_ = {};
        queue_ = {};
        device_ = {};
        rtv_size_ = 0;
        base_initialized_[0] = false;
        base_initialized_[1] = false;
        overlay_initialized_[0] = false;
        overlay_initialized_[1] = false;
    }

  private:
    device_result check_result(HRESULT result)
    {
        const auto classified = classify_result(result);
        if (classified == device_result::failed)
        {
            winrt::throw_hresult(result);
        }
        return classified;
    }

    device_result create_swapchain(IDXGIFactory2 *factory, const DXGI_SWAP_CHAIN_DESC1 &desc, bool overlay)
    {
        winrt::com_ptr<IDXGISwapChain1> swapchain;
        if (const auto result = check_result(
                factory->CreateSwapChainForComposition(queue_.get(), &desc, nullptr, swapchain.put()));
            result != device_result::success)
        {
            return result;
        }
        if (overlay)
        {
            overlay_swapchain_ = swapchain.as<IDXGISwapChain3>();
        }
        else
        {
            base_swapchain_ = swapchain.as<IDXGISwapChain3>();
        }
        return device_result::success;
    }

    device_result create_rtvs()
    {
        auto base_handle = base_rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        for (UINT index = 0; index < 2; ++index)
        {
            base_backbuffers_[index] = {};
            if (const auto result =
                    check_result(base_swapchain_->GetBuffer(index, IID_PPV_ARGS(base_backbuffers_[index].put())));
                result != device_result::success)
            {
                return result;
            }
            device_->CreateRenderTargetView(base_backbuffers_[index].get(), nullptr, base_handle);
            base_handle.ptr += rtv_size_;
            base_initialized_[index] = false;
        }
        auto overlay_handle = overlay_rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        for (UINT index = 0; index < 2; ++index)
        {
            overlay_backbuffers_[index] = {};
            if (const auto result = check_result(
                    overlay_swapchain_->GetBuffer(index, IID_PPV_ARGS(overlay_backbuffers_[index].put())));
                result != device_result::success)
            {
                return result;
            }
            device_->CreateRenderTargetView(overlay_backbuffers_[index].get(), nullptr, overlay_handle);
            overlay_handle.ptr += rtv_size_;
            overlay_initialized_[index] = false;
        }
        return device_result::success;
    }

    HWND window_{};
    winrt::com_ptr<ID3D12Device> device_;
    winrt::com_ptr<ID3D12CommandQueue> queue_;
    winrt::com_ptr<IDXGISwapChain3> base_swapchain_;
    winrt::com_ptr<IDXGISwapChain3> overlay_swapchain_;
    winrt::com_ptr<IDCompositionDevice> dcomp_device_;
    winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> root_visual_;
    winrt::com_ptr<IDCompositionVisual> base_visual_;
    winrt::com_ptr<IDCompositionVisual> overlay_visual_;
    winrt::com_ptr<ID3D12DescriptorHeap> base_rtv_heap_;
    winrt::com_ptr<ID3D12DescriptorHeap> overlay_rtv_heap_;
    winrt::com_ptr<ID3D12Resource> base_backbuffers_[2];
    winrt::com_ptr<ID3D12Resource> overlay_backbuffers_[2];
    UINT rtv_size_{};
    bool base_initialized_[2]{};
    bool overlay_initialized_[2]{};
};
} // namespace corehost::d3d12ui
