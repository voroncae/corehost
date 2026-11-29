#pragma once

#include "d3d12_command_context.hpp"
#include "d3d12_composition_layers.hpp"
#include "d3d12_image_cache.hpp"
#include "d3d12_pipeline_cache.hpp"
#include "d3d12_text_quad_batch.hpp"

#include <Windows.h>
#include <d3d12.h>

#include <array>

namespace corehost::d3d12ui
{
// Encodes one base or overlay frame. It owns no GPU objects; it exists to
// keep the per-frame command sequence and viewport setup in one cohesive
// place instead of spreading it through the window renderer.
class d3d12_frame_composer final
{
  public:
    device_result render_base(d3d12_command_context &commands, d3d12_composition_layers &layers,
                              const d3d12_pipeline_cache &pipelines, const d3d12_text_quad_batch &text,
                              const d3d12_image_cache &images, UINT width, UINT height,
                              const float clear_color[4], const RECT *dirty, float contrast,
                              const std::array<float, 4> &gamma_ratios) const
    {
        UINT index{};
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        const auto record_result = commands.record([&](ID3D12GraphicsCommandList *command_list) {
            if (const auto result = layers.begin_frame(false, command_list, rtv, index);
                result != device_result::success)
            {
                return result;
            }
            command_list->ClearRenderTargetView(rtv, clear_color, 0, nullptr);
            set_viewport(command_list, width, height, rtv);

            text.draw_text(command_list, width, height, pipelines, contrast, gamma_ratios);
            text.draw_color(command_list, width, height, pipelines, contrast, gamma_ratios);
            images.draw(command_list, width, height, pipelines, contrast, gamma_ratios);
            layers.end_frame(false, command_list, index);
            return device_result::success;
        });
        if (record_result != device_result::success)
        {
            return record_result;
        }
        return layers.present(false, index, dirty);
    }

    device_result render_overlay(d3d12_command_context &commands, d3d12_composition_layers &layers,
                                 const d3d12_pipeline_cache &pipelines, const d3d12_text_quad_batch &text,
                                 UINT width, UINT height, float contrast,
                                 const std::array<float, 4> &gamma_ratios) const
    {
        UINT index{};
        D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
        const auto record_result = commands.record([&](ID3D12GraphicsCommandList *command_list) {
            if (const auto result = layers.begin_frame(true, command_list, rtv, index);
                result != device_result::success)
            {
                return result;
            }
            const float transparent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            command_list->ClearRenderTargetView(rtv, transparent, 0, nullptr);
            set_viewport(command_list, width, height, rtv);
            text.draw_overlay(command_list, width, height, pipelines, contrast, gamma_ratios);
            layers.end_frame(true, command_list, index);
            return device_result::success;
        });
        if (record_result != device_result::success)
        {
            return record_result;
        }
        return layers.present(true, index, nullptr);
    }

  private:
    static void set_viewport(ID3D12GraphicsCommandList *command_list, UINT width, UINT height,
                             D3D12_CPU_DESCRIPTOR_HANDLE rtv)
    {
        D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        D3D12_RECT scissor{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        command_list->RSSetViewports(1, &viewport);
        command_list->RSSetScissorRects(1, &scissor);
        command_list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    }
};
} // namespace corehost::d3d12ui
