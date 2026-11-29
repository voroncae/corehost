# Buffer and Character-Container Audit

## raw_buffer location

`raw_buffer.hpp` now lives in `common/utility/` and defines the raw allocator
string/vector aliases in `corehost::utility`. `raw_byte_vector` accepts
trivially copyable values; non-trivial values keep the standard allocator.

## std::basic_string

| Use | Decision |
| --- | --- |
| Console kernel title/input/history (`utility::raw_u16string`) | raw, persistent members |
| TSF committed/finalized/composing buffers | raw u16 byte vectors; no c_str() needed |
| Window title, composition, command-line/parser, config, registry, shell, paths | std u16; allocation happens once per process/config change |
| Win32 ABI conversion | `utility::as_win32` / `as_win32_c_str` / `as_u16`; pure reinterpret, no temporary strings. NUL-terminated parameters use `win32::u16cstring_view`, non-NUL slices use `std::u16string_view`. |

`command_line_view` only needs a writable data pointer, not `c_str()`, so its
parsed-argument storage is a `std::vector<char16_t>`. Buffers that must remain
NUL-terminated for Win32 (`CreateFileW`, `CreateProcessW`, registry names,
window titles) stay in `std::u16string`.

## std::vector

| Container | Decision |
| --- | --- |
| renderer quads, PTY batches, image RGBA, style/image tables, console ctrl events, alias views, private modes | raw byte vector |
| `row_block`, `cell`, `snapshot_row`, `renderer_cell`, `hyperlink`, `input_event`, `alias_entry` | standard vector: non-trivial element lifetime/destruction is required |
| Reflow/selection scratch local vectors | standard vector; allocated only on resize/search/user actions |
| `source_mailbox` slots | standard container; queue transfers ownership |

## bizwen::deque

Used for ordered queues/history (`command_history`, `input_event` queue,
`screen_buffer` rows/history, atlas regions, raw ingress). Deque gives stable
front/back operations and does not expose a raw allocation policy; converting
to a contiguous raw buffer would change queue complexity or lifetime rules, so
these remain deques.

## std::flat_map

`hyperlink`, `image`, `style` tables use flat maps with non-trivial or
composite keys. Raw buffers cannot replace the map's sorted vector storage
through the public API. `hyperlink` already stores its owned keys as
`raw_u16string`.

## Function-local buffers

Persisted as members:

- renderer image sets and composition cells (previously per-frame locals);
- renderer quad vectors;
- TSF edit buffers;
- console/input scratch buffers that were already members.

Still local by design:

- `select_word` text/cell vectors (mouse action);
- UIA `text_snapshot` (assistive-technology request, not per-frame);
- screen reflow/source/output vectors (resize/reflow only);
- registry/config conversion buffers (startup/config reload);
- Win32 attribute lists and temporary path buffers (process creation only).

## wchar_t audit

No source file (including the benchmark harness) owns `std::wstring`,
`std::array<wchar_t>`, `std::vector<wchar_t>`, `std::deque<wchar_t>` or
wchar-keyed flat maps. Remaining occurrences are only borrowed ABI views:

- `common/utility/abi_string.hpp`: `as_win32`/`as_u16` reinterpret views;
- `common/com/bstring.hpp`: borrowed `std::wstring_view` constructor for BSTR.

All owned text containers are `char16_t`; conversion happens only at Win32,
DWrite, TSF and COM boundaries. NUL-terminated parameters use
`win32::u16cstring_view`.

## Verification

- full build of corehost, corehostw, conpty and tests;
- 48/48 ctest cases pass;
- runtime smoke: `corehostw.exe edit.exe` and default PowerShell.