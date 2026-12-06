# Third-party libraries

Copied by hand at a fixed version, no package manager (plan, section 4). Only the files the
build needs are kept; each folder keeps its license file.

| Library | Version | Commit | License | Kept |
|---|---|---|---|---|
| [Dear ImGui](https://github.com/ocornut/imgui) | v1.93.1 | 1ddd7ee13d12cf2663ca175141e38398fab39711 | MIT (`imgui/LICENSE.txt`) | core sources, `backends/imgui_impl_win32.*`, `backends/imgui_impl_dx11.*` |
| [nlohmann/json](https://github.com/nlohmann/json) | v3.12.0 | 55f93686c01528224f448c19128836e7df245f72 | MIT (`nlohmann_json/LICENSE.MIT`) | `single_include` headers |
| [wil](https://github.com/microsoft/wil) | v1.0.260126.7 | cbf677fb0a942557d08fd129f4c106a76247b2ec | MIT (`wil/LICENSE`) | `include/wil` |
| [doctest](https://github.com/doctest/doctest) | v2.5.3 | 2d0a9359a60c51affe2a9bebb1be1dca47868151 | MIT (`doctest/LICENSE.txt`) | `doctest.h` |

To update one: clone the new tag, copy the same files over, rebuild, run the tests and
update this table.
