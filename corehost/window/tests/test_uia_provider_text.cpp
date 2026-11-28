#include "console.hpp"
#include "renderer_view.hpp"
#include "uia_provider.hpp"

#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cstdio>
#include <cwchar>
#include <string>

int main()
{
    corehost::window::console console{40, 4};
    const std::u16string line = u"UIA-HELLO";
    for (std::size_t x = 0; x < line.size(); ++x)
    {
        (void)console.buffer().write_scalar(x, 0, line[x], corehost::screen::cell_style{});
    }
    auto view = corehost::window::capture_renderer_view(console);
    win32::srwlock mutex;
    auto provider = winrt::make<corehost::window::uia_provider>(nullptr, view, mutex);
    auto text_pattern = provider.as<ITextProvider>();

    winrt::com_ptr<ITextRangeProvider> range;
    BSTR text = nullptr;
    const auto range_hr = text_pattern->get_DocumentRange(range.put());
    const auto text_hr = range ? range->GetText(-1, &text) : E_FAIL;
    const bool found = text != nullptr && std::wcsstr(text, L"UIA-HELLO") != nullptr;
    if (text != nullptr)
    {
        ::SysFreeString(text);
    }

    if (FAILED(range_hr) || FAILED(text_hr) || !found)
    {
        std::fprintf(stderr, "uia document text failed\n");
        return EXIT_FAILURE;
    }

    std::printf("uia document text passed\n");
    return EXIT_SUCCESS;
}
