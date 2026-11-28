add_executable(test_text_metrics
    test_text_metrics.cpp
)
target_link_libraries(test_text_metrics PRIVATE libuitext)
add_test(NAME UiText.Metrics COMMAND test_text_metrics)
set_tests_properties(UiText.Metrics PROPERTIES LABELS "uitext" TIMEOUT 30)

add_executable(test_uia
    test_uia.cpp
)
target_link_libraries(test_uia PRIVATE uiautomationcore ole32 oleaut32 user32)
add_dependencies(test_uia corehostw)
add_test(NAME Window.UIA COMMAND test_uia $<TARGET_FILE:corehostw>)
set_tests_properties(Window.UIA PROPERTIES LABELS "window;uia" TIMEOUT 30 DISABLED TRUE)
add_executable(test_window_snapshot
    test_window_snapshot.cpp
)
target_link_libraries(test_window_snapshot PRIVATE libcoreui)
add_test(NAME Window.Snapshot COMMAND test_window_snapshot)
set_tests_properties(Window.Snapshot PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_real_window_source
    test_real_window_source.cpp
)
target_link_libraries(test_real_window_source PRIVATE libcorewindow)
add_test(NAME Window.RealSource COMMAND test_real_window_source)
set_tests_properties(Window.RealSource PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_tsf_input
    test_window_tsf_input.cpp
)
target_link_libraries(test_window_tsf_input PRIVATE libcorewindow)
add_test(NAME Window.TsfDisabled COMMAND test_window_tsf_input)
set_tests_properties(Window.TsfDisabled PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_tsf_enabled
    test_window_tsf_enabled.cpp
)
target_link_libraries(test_window_tsf_enabled PRIVATE libcorewindow)
add_test(NAME Window.TsfEnabled COMMAND test_window_tsf_enabled)
set_tests_properties(Window.TsfEnabled PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_tsf_bridge
    test_window_tsf_bridge.cpp
)
target_link_libraries(test_window_tsf_bridge PRIVATE libcorewindow)
add_test(NAME Window.TsfBridge COMMAND test_window_tsf_bridge)
set_tests_properties(Window.TsfBridge PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_clipboard
    test_window_clipboard.cpp
)
target_link_libraries(test_window_clipboard PRIVATE libcorewindow)
add_test(NAME Window.Clipboard COMMAND test_window_clipboard)
set_tests_properties(Window.Clipboard PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view
    test_renderer_view.cpp
)
target_link_libraries(test_renderer_view PRIVATE libcoreui)
add_test(NAME Window.RendererView COMMAND test_renderer_view)
set_tests_properties(Window.RendererView PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_scroll_model
    test_scroll_model.cpp
)
target_link_libraries(test_scroll_model PRIVATE libcoreui)
add_test(NAME Window.ScrollModel COMMAND test_scroll_model)
set_tests_properties(Window.ScrollModel PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_resize_model
    test_resize_model.cpp
)
target_link_libraries(test_resize_model PRIVATE libcoreui)
add_test(NAME Window.ResizeModel COMMAND test_resize_model)
set_tests_properties(Window.ResizeModel PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_worker
    test_renderer_view_worker.cpp
)
target_link_libraries(test_renderer_view_worker PRIVATE libcoreui)
add_test(NAME Window.RendererViewWorker COMMAND test_renderer_view_worker)
set_tests_properties(Window.RendererViewWorker PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_kernel
    test_renderer_view_kernel.cpp
)
target_link_libraries(test_renderer_view_kernel PRIVATE libcoreui)
add_test(NAME Window.RendererViewKernel COMMAND test_renderer_view_kernel)
set_tests_properties(Window.RendererViewKernel PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_source
    test_renderer_view_source.cpp
)
target_link_libraries(test_renderer_view_source PRIVATE libcoreui)
add_test(NAME Window.RendererViewSource COMMAND test_renderer_view_source)
set_tests_properties(Window.RendererViewSource PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_smoke
    test_renderer_view_smoke.cpp
)
target_link_libraries(test_renderer_view_smoke PRIVATE libcoreui libcorewindow)
add_test(NAME Window.RendererViewSmoke COMMAND test_renderer_view_smoke)
set_tests_properties(Window.RendererViewSmoke PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_kernel_smoke
    test_renderer_view_kernel_smoke.cpp
)
target_link_libraries(test_renderer_view_kernel_smoke PRIVATE libcoreui libcorewindow libconsole)
add_test(NAME Window.RendererViewKernelSmoke COMMAND test_renderer_view_kernel_smoke)
set_tests_properties(Window.RendererViewKernelSmoke PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_real_window_app
    test_real_window_app.cpp
    ../window_client_process.cpp
)
target_link_libraries(test_real_window_app PRIVATE libcorewindow libcorepty)
target_include_directories(test_real_window_app PRIVATE ${CMAKE_SOURCE_DIR}/corehost/window)
add_test(NAME Window.RealWindowApp COMMAND test_real_window_app)
set_tests_properties(Window.RealWindowApp PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_real_window_mouse
    test_real_window_mouse.cpp
)
target_link_libraries(test_real_window_mouse PRIVATE libcorewindow)
add_test(NAME Window.RealWindowMouse COMMAND test_real_window_mouse)
set_tests_properties(Window.RealWindowMouse PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_uia_provider_compile
    test_uia_provider_compile.cpp
)
target_link_libraries(test_uia_provider_compile PRIVATE libcorewindow libcoreui)
add_test(NAME Window.UIAProviderCompile COMMAND test_uia_provider_compile)
set_tests_properties(Window.UIAProviderCompile PROPERTIES LABELS "window;uia" TIMEOUT 30)
add_executable(test_uia_provider_text
    test_uia_provider_text.cpp
)
target_link_libraries(test_uia_provider_text PRIVATE libcorewindow libcoreui)
add_test(NAME Window.UIAProviderText COMMAND test_uia_provider_text)
set_tests_properties(Window.UIAProviderText PROPERTIES LABELS "window;uia" TIMEOUT 30)