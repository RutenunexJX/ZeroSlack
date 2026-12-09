# ZeroSlack

Current version: `v0.35.29`

Release 0.35.29 lets you drag a workspace tab from the title bar onto a DeskGrid map to link that workspace. You can drag an inactive tab and continue editing the current workspace. Dropping or cancelling preserves unsaved edits.

Release 0.35.28 distinguishes HDL files in case-sensitive Windows directories and reports changes to parameter defaults in Semantic Diff. Design reuses counts for shared module subtrees. This release also fixes independent port and instance alignment, block-comment highlighting, package import insertion and whole-word search.

Release 0.35.27 preserves the window size and unsaved tabs when switching workspaces. It improves editor navigation, workspace switching and Activity updates in multi-project sessions.

Release 0.35.26 adds state transition graphs for the selected elaborated instance. Select a transition to open its assignment in the source. The graph distinguishes conditional reset outcomes and recognizes equality and inequality tests.

Release 0.35.25 organizes Settings into Appearance, Editor and General. Existing custom keyboard bindings are preserved. Editing a search invalidates its replacement preview immediately. File monitoring resumes after a containing directory is replaced and preserves unsaved edits.

Release 0.35.24 speeds up workspace search, template candidates, signal feedback and editor navigation. DeskGrid can open an isolated ZeroSlack workspace at a source location. Wave blocks use the bundled Tickx editor. Existing projects keep their HDL, templates and reference files when upgrading from the embedded xIPs browser and asset adapter.

Release 0.35.6 adds cross-file block movement, independent copies and cut/paste, named appearance presets, gutter placement, and editable Wave blocks using the accepted Tickx 0.15.10 component. User templates can be managed without recompilation; built-in code templates are cleared. The left add menu restores Files and Design. Functional acceptance is retained with separate release build and package evidence. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.5 persists validated semantic workspace results, filters Design hierarchy to real instances, and separates selection from source navigation. Context menus and nested module diagrams share lightweight snapshot queries; instance parameter and port editing retain read-only and stale-source guards. QuestaSim waveform palettes are restored, and bottom tabs use a single compact shape. Functional acceptance combines valid prior results with targeted repairs and rechecks; release-specific build and package verification retain their own identities. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.4 restores nested module diagrams and reorganizes Design roots, unifies dock tabs and sidebar icons, reduces the welcome page to recent workspaces, and improves Settings contrast. Inline blocks support shared editing, appearance settings, drag-out pages and gutter reattachment; Pinloom references validate capabilities before opening. Functional acceptance is retained with release-specific build and package checks. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.1 fixes virtual-column editing and local-folding boundaries. It includes native xIPs 2.16.2; the asset adapter remains 2.14.2. Functional acceptance is reused with release-specific build and package verification.

Release 0.35.0 runs simulation from the selected testbench and resolves its compilation dependencies automatically. Main, left, right and bottom hosts share movable tabs; code, Markdown and block views share document content, while PDF tabs provide read-only viewing. The left host can create Markdown and block documents. Simulation duration is controlled by the testbench. Acceptance reuses the recorded full run plus successful targeted repairs and actual GUI/Questa checks; nine policy-restricted tests remain unverified. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.1 and the independent asset adapter 2.14.2.

Release 0.34.0 adds slash-triggered templates and inline text, image and reference blocks in the code editor. Templates become ordinary source code; blocks remain in associated files and block-only saves preserve source bytes and modification time. Ctrl+Space retains Symbols and Commands. Scoped acceptance combines 241/246 original results with successful targeted retests for 246 effective passes; this is not a new full-regression run. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.1 and the independent asset adapter 2.14.2.

Release 0.33.5 removes the New TB editor action, New testbench context action, Create Demo TB action and their dedicated generation workflow. Existing and handwritten TBs, ordinary templates, formatting, TB selection and simulation remain available. The accepted pre-version candidate passed 245 tests; 10 policy-restricted entries were not launched, with no actual failures or timeouts. SDK/Runtime remains 1.0.2; xIPs native 2.16.0 and asset adapter 2.14.2 are retained.

Release 0.33.4 introduces native linked-context rails, stacked reference groups and connector overlays, retires the linked Web canvas runtime, and adds a dismissible legacy-board notice with defensive loading coverage. The accepted 0.33.3 source candidate passed 245 tests; 10 policy-restricted entries were not launched. Canvas payloads remain in board files; no user-data migration or legacy-content extraction was performed. SDK/Runtime remains 1.0.2. The installed xIPs native component 2.16.0 and independent asset adapter 2.14.2 are retained.

Release 0.33.3 strengthens managed regression coverage, focus and clipboard preparation, and Design preparation diagnostics. The accepted pre-version candidate passed 241 tests with 10 policy-restricted entries intercepted. The late Design request source and intermittent TB save cause remain unresolved. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.33.2 closes the reproduced full-regression failures and corrects editor parsing/highlighting, ordinary document saves, navigation refreshes and compact toolbar restoration. Test execution uses explicit runtime paths and per-process Qt evidence. The accepted candidate passed all 238 managed tests; bare CTest passed 239 with 10 policy-restricted tests not launched. Existing timeout limits, protected resources and scope restrictions remain enforced. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.33.1 retires the TB root/DUT templates, region UI and F24 template lock while preserving ordinary templates, slots, existing TBs and simulation. Ela is the sole UI backend; narrow panels, first-frame layout, recovery and session handling incorporate the accepted fixes. Four analysis views share the in-repository insightgraph component. Release preparation verifies the default ALL build, protected-resource policy and required layout checks. Scoped acceptance retains 29 pre-existing full-regression failures. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.33.0 adds native signal tracing, usage heatmaps and static feedback analysis from semantic dependency evidence. Trace branches, selections and references remain consistent across modes and panel hosts. Primary controls are compact, references open on demand, and feedback diagrams connect at node boundaries with bounded automatic fitting. Design remains the shared hierarchy source. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.32.13 streamlines Linked context, Simulation and Build inputs, adds compact navigation tabs and inline Design top selection, and opens Settings in a reusable nonmodal dialog. Files icons share a consistent content box, and narrow Ela editor tabs preserve readable labels. Related UI regression fixtures and per-test diagnostic logs are updated. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.32.12 adds Linked context mode: the native code editor stays editable beside the complete AFFiNE Edgeless canvas. Code-linked references support enlargement, original-document opening, native grouping and connectors, per-file saved boards, and conflict-safe recovery. Open Project > View > Linked context. WebView2 Evergreen Runtime is required. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.32.11 adds native document tabs for Markdown (MarkText Muya) and block documents (BlockSuite), externally replaceable welcome animations, and PDF selection previews at code links with enlargement and precise original-document opening through Pinloom. WebView2 Evergreen Runtime is required for document editors. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.32.10 reduces repeated path resolution while filling grouped Files trees. Existing subprojects, automatic compilation order and template editing remain unchanged. SDK/Runtime stays 1.0.2 and embedded xIPs stays 2.14.2.

Release 0.32.6 enters a selected TB region with one Enter. Selecting a DUT module applies default parameters and creates declarations, an instance and port connections together; optional customization remains available. Package-qualified UART ports are preserved. Escape cancels search without unlocking, and subsequent code input retains its cursor or selection. SDK/Runtime stays 1.0.2 and embedded xIPs stays 2.14.2.

Release 0.32.5 requires Enter to insert every template, exposes selectable TB regions and keeps Up/Down navigation within the current parent. Enter descends; Ctrl+Enter leaves input editing and then returns one level at a time. The editor shows persistent F24-held and template-lock feedback with the current path. Existing nested templates, input boundaries, undo/redo and saved data remain compatible. SDK/Runtime stays 1.0.2 and embedded xIPs stays 2.14.2.

Release 0.32.4 adds data-defined @tb, @dut, @clk_init and @reset user templates. Existing capability v1 operations, constrained inputs and expressions allow same-class additions without rebuilding ZeroSlack. DUT ports and clock/reset roles use Slang evidence. Editable catalogs and the preserving merge utility ship under templates/. SDK/Runtime remains 1.0.2 and embedded xIPs remains 2.14.2.

Release 0.32.3 fixes module-scope simulation driver insertion and adds F24 template authoring in the existing editor. Nested editing regions mix handwritten code and child templates while fixed code remains protected in locked mode. Input slots, undo/redo and saved nesting are preserved. Code slots reuse structural indentation; applicable candidates are filtered before the result limit and the template popup contracts with its results. SDK/Runtime remains 1.0.2 and native xIPs remains 2.14.2.

Release 0.32.2 limits Templates completion to simulation templates and fixes Enter insertion from the ordinary Templates category. Both ordinary and @-filtered entries share complete document revision and catalog guards. Built-in, user and file-local simulation templates retain input slots and undo/redo. SuiteApp SDK/Runtime remains 1.0.2; native xIPs remains 2.14.2 with the existing separate asset adapter.

Release 0.32.1 moves simulation templates into ZeroSlack, with @-filtered Ctrl+Space completion, single-line results, scoped inputs and file-local commands. Package assets use explicit versioned synchronization with recoverable project-reference updates. Structured simulation events appear in the bottom panel. zeroslack-cli format shares the editor formatter and supports check/write modes. SuiteApp SDK/Runtime remains 1.0.2; native xIPs is 2.14.2 with a separate asset adapter.

Release 0.31.27 hardens document saves, workspace sessions and delayed source navigation against stale inputs. File actions preserve the confirmed source generation across Save All, reject incomplete directory enumeration, and report partial disk commits explicitly. Suite context identity, analysis handoff and template bounds retain the accepted R1–R6 protections. SuiteApp SDK remains 1.0.1; its separately documented multi-instance unregister limitation remains open.

Release 0.31.26 enables SuiteApp SDK 1.0.1 for GUI providers and CLI context resolution. Open documents, including empty unsaved text, remain authoritative for source previews. Package metadata records the compiled SDK capabilities.

Release 0.31.25 fixes RTL source identity, current-file diagnostics and stale
shared-document selection state. Read-only editor commands share the existing
write guard; diagnostic projections avoid repeated unchanged work. Workspace
scanning validates the handoff to native watchers and prunes directory-junction
cycles while preserving acyclic aliases. Scoped replacement rejects previews
outside an explicitly empty current scope. R3–R6 acceptance and measured costs
are recorded in the [architecture backlog](docs/architecture-redundancy-backlog.md).

Release 0.31.24 shares insertion and file-creation guards, immutable source
previews and token-based navigation, while retaining history after failed jumps.
Template mirroring respects the editing view and transaction. Semantic queries
bind members to their actual declarations and access paths, avoiding false
cross-member relationships. Stable symbol IDs now use zsym-v2, exact IDs use
zexact-v1, and CLI cache schema 5 rebuilds older caches; consumers must refresh
stored IDs from a new scan. R1/R2 scoped acceptance and remaining performance
costs are recorded in the [architecture backlog](docs/architecture-redundancy-backlog.md).

Release 0.31.23 extends stable document identity to saving, recovery and file
operations. Edit rollback preserves changes owned by other writers; independent
processes retain separate recovery records, and configuration commits detect
conflicting drafts. Failed undo remains recoverable, pending sessions survive
reopening, and CLI output uses consistent inputs and complete output budgets.
Batch edits reuse computed positions and semantic decorations bound queued work.
The accepted ten-item scope, measured development builds and existing test
limitations are recorded in the [architecture backlog](docs/architecture-redundancy-backlog.md).

Release 0.31.22 reduces repeated work in recovery snapshots, document view
updates, temporary search, formatting and template filtering. Document identity
remains stable when path aliases change; edit transactions retain consistent
text coordinates and monotonic revision checks. Settings drafts survive workspace
switches, and invalid configuration or Pinloom link data is protected from writes.
The completed AR-12 through AR-28 review, performance measurements and remaining
test limitations are recorded in the [architecture backlog](docs/architecture-redundancy-backlog.md).

Release 0.31.21 separates the reusable Documents and Semantic libraries from the
UI and keeps the CLI independent of Widgets and Ela. Editor views share document
parsing; graph reports and target validation run through one background session.
Document commands, edit transactions, popup navigation, Ela flow layout and
animation policy now reuse shared owners instead of parallel implementations.
Measured three-view event-loop stalls decreased; single-view completed-work
time remained about 2.4–2.6% above the previous baseline. See the
[accepted architecture review](docs/architecture-redundancy-backlog.md) for scope
and measurement limits. These timings describe the accepted development build.

Release 0.31.20 unified workspace analysis and publication, retaining validated
workspace states within a bounded cache, and cancels obsolete work inside Slang.
Directory watching, Design updates, search catalogs and editor syntax work now
avoid unnecessary synchronous processing. Cancellation and workspace switching
preserve request completion and file-watch ownership.

Five paired runs on a generated 1,026-file workspace reduced median complete
readiness from 45–55 seconds to 15–16 seconds, revisits from about 56 seconds to
1.9 seconds, and peak private memory from 10.02 GiB to 3.13 GiB. These are fixture
measurements, not guarantees for arbitrary projects. True semantic changes still
require full ordered compilation; ordinary key medians increased by 2–3 ms and
first visible Design readiness by about 0.10 seconds.

The integrated simulation workbench runs independently of the SuiteApp SDK. Workspace templates bind directly to local HDL sources.

Maintenance policy (2026-09-22): Ela is the only maintained UI version.
Future implementation, validation and releases target the Ela-based `ZeroSlack`.
Retired backend selection and preview packaging have been removed.

Repository navigation: [source and file categories](ARCHITECTURE.md).

ZeroSlack is a Qt 6 desktop environment for navigating, understanding, and
editing SystemVerilog workspaces. It combines an incremental editor syntax
model with workspace-wide semantic analysis, relationship views, diagnostics,
and preview-first RTL editing workflows.

Context Workspace provides independent source, analysis and Pinloom panels.
The Workspace Hub summary panel has been removed. Explicit Pinloom,
Tickx and Csrio associations remain available to automation:

```powershell
zeroslack-cli suite-context <workspace> --file rtl/top.sv --line 42 `
  --symbol dma_ready --include pinloom,wave,regmap --max-tokens 4000
```

Wave and RegMap associations use `.zeroslack/suite-references.json`; its schema
is `schemas/suite-references-v1.schema.json`.

## Capabilities

This section is an index. Each row states what ZeroSlack does in one line; the detail,
including every shortcut and edge case, lives in the linked chapter or contract document.

| Area | Capability | Detail |
| --- | --- | --- |
| Shell | An empty workspace opens to a compact start page with the Open Project icon and recent project paths; Navigation and Context use full-height columns when editing, with a drawer under the editor and no status bar. | [manual §3](用户手册.md) |
| Shell | Non-editor text follows a proportional typography hierarchy with distinct headings and metadata. | [architecture, visual system](ARCHITECTURE.md) |
| Editing | Editor backgrounds include Resting, Peekaboo and Balancing illustrations, custom images, an off option and opacity control; artwork stays fixed beneath the code while scrolling. | [manual §17](用户手册.md) |
| Panels | Problems and Activity are permanent; Search and Change Preview use the drawer, while Connections opens in a central tab. The optional pages are created on first use and retain their state on reopen. Activity counts unread important messages and clears on open. | [manual §3.3](用户手册.md) |
| Gutter | The number lane sizes itself by line count, diagnostics and Pinloom links share one marker lane, and folding sits beside the code. | [manual §3](用户手册.md) |
| Workspaces | Open, switch, close, rename and revisit multiple workspaces; configure include dirs, defines, ignored dirs, source extensions and the active top module. | [manual §4](用户手册.md) |
| Workspaces | Cached files appear immediately and are reconciled with the directory in the background, so changes made while a workspace was inactive are found without re-analyzing unchanged files. | [manual §4.1](用户手册.md) |
| Sessions | Tabs, layout, navigation filters and scan state restore from local application storage; a workspace `.zs` file is only a read-only legacy import source. | [manual §4.3](用户手册.md) |
| Editing | Incremental highlighting, folding, structural navigation, formatter with ordinary and type-parameter alignment, multi-cursor and column operations, split views, templates, and line/selection operations including triple-click line selection. | [manual §5–§6](用户手册.md), [§13](用户手册.md), [§14](用户手册.md) |
| Editing | The editor context menu is a compact icon-only ring; unavailable actions stay gray and explain why on hover. | [manual §6.1](用户手册.md) |
| Completion | `Ctrl+Space` opens Symbols and Commands. Symbols provides scoped semantic completion; `m <filter>` inserts modules with parameter and port slots. Templates and `@` template expansion are no longer available from this panel. Existing template files and slot editing are retained. |
| Templates and blocks | Type `/` at any editable position to search; Enter inserts the selected resource. `/` followed immediately by Space writes `/ ` literally. Templates generate editable source with temporary inputs. Text notes, images and object previews live between source lines and save in portable association files. | [manual §8](用户手册.md), [resource format](resources/templates/README.md) |
| Semantics | Slang-backed symbols, diagnostics, definitions, references, relationships, hierarchy, hover and effective compile-time values from the current workspace snapshot. | [manual §10–§11](用户手册.md) |
| Semantics | A clean `Ctrl+S` is a true no-op; changed saves classify their impact and schedule only the needed work off the UI thread, and trivia-only edits never invoke Slang. | [manual §20](用户手册.md) |
| Semantics | Unsaved comment and whitespace edits recover semantic availability after 250 ms of idle time when worker validation proves equivalence; other unsaved edits still require saving. | [manual §20](用户手册.md) |
| Search | `Ctrl+F` / `Ctrl+H` use an inline editor bar; `Ctrl+Shift+F` / `Ctrl+Shift+H` open workspace search and guarded replace. | [manual §12](用户手册.md) |
| Context | The right-side rail opens sections that tile vertically in the sidebar or horizontally in the bottom area, resize at shared dividers, float into native windows, or hide together with `Ctrl+2`. | [manual §5.4](用户手册.md) |
| Context | Temporary source editing uses one in-editor Peek that pins into the sidebar without losing the live editor, undo state, search history or restore identity. | [manual §5.4](用户手册.md) |
| Insights | State-transition and FSM views, nested module block diagrams, signal-kernel graphs, and usage hotspots with Track/Matrix views. | [manual §15](用户手册.md) |
| Insights | Each insight section renders the real view through the same surface the full view uses; source Actions retarget and pin the matching section instead of opening a central tab. | [manual §3, §16](用户手册.md), [architecture](ARCHITECTURE.md) |
| RTL edits | Preview-first rename, connection transform, expose-to-top, scoped replace, instance-pair connection and multi-signal propagation, including module-port synchronization across all instances in one Change Preview transaction. | [manual §17](用户手册.md) |
| Simulation | Select an existing TB and top in Simulation, then Run with automatically resolved compilation dependencies. Run log and Simulation events show the current run; Questa's Wave window displays the recorded hierarchy signals. | [manual §3.4](用户手册.md) |
| Suite | Independent context panels and versioned cross-application associations remain available through public contracts and read-only CLI queries. | [AppSuite integration](docs/suite.md), [manual §20](用户手册.md) |
| Settings | Themes including Catppuccin, fonts, shortcuts by Action ID, annotations, analysis, integration and layout; every category except the theme can be scoped globally or per workspace. | [manual §18](用户手册.md) |

Ownership boundary: native documents and external application data stay with their owners.
External application resources use the Suite integration boundary. ZeroSlack's workspace simulation
controller owns its Questa session, run log and event model independently of their panels; external application data remains
with its owner.
Checks that have never been run on a real desktop are listed in
[unverified manual checks](docs/unverified-manual-checks.md).

## Suite application protocol

ZeroSlack is a `suite-app/v1` provider. It resolves
`zeroslack://source?file=...&line=...&column=...` and
`zeroslack://symbol/<stable-id>?workspace=...`, exposes the
`zeroslack.source.reveal` and `zeroslack.symbol.reveal` actions, and publishes the model Surface
`zeroslack.source.preview`. The adapter uses the neutral `SuiteApp::suiteapp`
SDK; it does not read another application's database or include another
application's private headers.

The optional Runtime is located through `SUITEAPP_RUNTIME_EXECUTABLE`, a local
or sibling `Runtime` directory, or `PATH`. If it is absent, ZeroSlack continues
to run normally and only suite discovery is unavailable. The complete contract
and cross-application verification record are in
[AppSuite integration](docs/suite.md).

## Workspace and file CLI

`zeroslack-cli.exe` reuses the Slang semantic pipeline without opening a GUI.
It emits versioned JSON, JSONL, or Markdown for workspace summaries, source
context, stable symbols, Pinloom code-link metadata, impact graphs, Git changes,
and token-bounded AI bundles. Its semantic cache is stored in the user cache
directory and never in the RTL workspace. The explicit-file `format` command
uses the same formatter and defaults as the editor; check is the default, and
only `--write` changes the file. Other commands remain read-only.

```powershell
zeroslack-cli format rtl/top.sv --check
zeroslack-cli format rtl/top.sv --write
zeroslack-cli scan <workspace>
zeroslack-cli summary <workspace>
zeroslack-cli context <workspace> --file rtl/top.sv --line 120
zeroslack-cli bundle <workspace> --query dma --max-tokens 6000 --format markdown
```

The complete command and cache contract is documented in
[integrations](docs/integrations.md).

## Build, run, and test

Requirements are CMake 3.27 or newer, a C++20/C99 toolchain, Qt 6.10.2 with Core,
Gui, Widgets, WidgetsPrivate, Concurrent, Svg, and Test modules, Ninja or another CMake
generator, and initialized `thirdparty/slang`, `thirdparty/tree_sitter`, and
`thirdparty/tree_sitter_systemverilog` sources.

```powershell
git submodule update --init --recursive
cmake -S . -B build/local -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH=<qt-prefix> -DZEROSLACK_ENABLE_ELA=ON
cmake --build build/local
build/local/ZeroSlack.exe
build/local/zeroslack-cli.exe --help
# Resolve CTest before stripping PATH; use absolute tool paths.
$ctestExe = (Get-Command ctest).Source
$testSavedPath = $env:PATH
try {
    $env:PATH = Join-Path $env:SystemRoot 'System32'
    & $ctestExe --test-dir build/local --output-on-failure -j1
} finally {
    $env:PATH = $testSavedPath
}
```

Bare CTest retains policy-restricted registrations as nonzero failures. The managed
`scripts/release_gate.py` entry records its selected and restricted sets separately;
neither entry requires a UI-backend environment override or a name exclusion.

## Panel lifecycle

Settings, Search / Replace, Change Preview and Connections construct their heavy widgets only
on first use. Settings values and workspace context remain available before opening Settings.
Hidden drawer state is retained until its page exists; closing and reopening reuses that page.
Problems and Activity retain their lightweight models and badge updates. Specialized insight
surfaces remain provider-created on demand. Fold Shelf, custom Fold Region and the old static
Wave Preview / Wave Simulation insight pages are retired. Syntax folding, the four specialized
diagrams and the current TB-driven Questa simulation remain available. Run log and Simulation
events can be closed or moved without stopping the run; reopening them restores the current
results. Run waveforms are viewed in Questa, independently of the retired insight pages.

The retired Module Brief, Signal Journey and Clock/Reset Map report pages are removed.
Shared signal-relationship analysis, clock/reset facts and semantic Diff rendering remain available.
Semantic Diff compares the tokens in each parameter's declared default. Spacing between tokens and
comments compare equal. Changing `16` to `8 + 8` appears as a change even when both evaluate
to 16 or an instance overrides the parameter.

## Versioning and release

`VERSION` is the single manually maintained product version source and must contain exactly
one SemVer value in strict `X.Y.Z` numeric form. Current controlled baseline: `v0.35.1`.
CMake generates `generated/version.h`, which supplies the application title/status version and
the GUI tests. `version_documentation_guard` checks the generated header and the version
markers in this README, the user manual and the package README.

- Every accepted code delivery increments the product version before it is pushed or packaged;
  use at least a `PATCH` increment even for a defect-only delivery.
- `PATCH`: defect fixes and quality improvements to existing behavior.
- `MINOR`: complete new user features or user workflow extensions.
- `MAJOR`: stable compatibility commitments. Before `1.0.0`, ZeroSlack stays in the `0.x` line.
- Dependency versions are tracked separately; the user-visible product version carries no
  dependency labels.

Release steps: update `VERSION`; reconfigure CMake so `generated/version.h` is regenerated;
build and run the Ela release verification targets. A committed release can carry a tag
named `vX.Y.Z`. Stage with `scripts/package-release.ps1 -Formal`, then publish the verified
`ZeroSlack-win64` directory under the local Nutstore `PinloomRoot\AppPackage\AppSuite\Apps`
root (`D:\PinloomRoot\AppPackage\AppSuite\Apps` on the current machine). Pass explicit
local build and toolchain paths to the packaging script; its defaults refer to the original machine.
The executable is `ZeroSlack.exe`; the package directory never includes the version.
Replace the current local package and update the suite manifest and shortcuts.
The local 0.31.18 replacement retains a recoverable previous-package backup as requested.
Releases no longer create ZIP archives. The product
version is recorded in `VERSION`, the application display and guarded documents.
When a working-tree package is explicitly requested without committing or tagging, use
`-Formal -AllowDirty`. Its build-info records the actual base revision, dirty state and
a null releaseTag; packaging never creates a commit or tag. The default clean-source
check remains in force unless -AllowDirty is supplied.
The former classic release channel is no longer maintained.
Release 0.31.18 improves indentation while typing module parameter/port lists and
incomplete or nested if/else, always and case constructs. Closing delimiters and
end/endcase/endmodule align with their opening structure. Generated delimiter
tracking preserves continuation indentation and repeated-close behavior after undo/redo.
Release 0.31.17 fixes workspace-analysis handoff and removes redundant search, document, catalog, marker and semantic-query work.

The current release is `0.35.1`. Ela is the sole formal package,
replacing the former classic package with the normal ZeroSlack name. The existing
`ZeroSlack/ZeroSlack-Ela` INI storage identity is retained to preserve settings and sessions.
`package-ela.ps1` forwards to the same release script for compatibility.
Release 0.31.16 preserves Files tree selection and scrolling when returning from Design,
and animates the bottom panel through live editor/background layout changes. Temporary
window constraints preserve the user's preferred panel height. Context views can be
dragged from the sidebar into floating windows, docked on the left, or placed horizontally
beside Problems/Activity, retaining their contents and saved sizes. The hotspot view
shows all seven roles without role checkboxes. Kernel, Module, Hotspot and State
use distinct vector icons; the toolbox keeps its icon matrix and hover names.
Release 0.31.15 reduces sidebar stutter while keeping the live editor, background,
text appearance and editing state. It preserves Ela's native sibling-window policy,
avoids redundant opaque background painting, retains scaled backgrounds in a bounded
shared cache and draws semantic foreground colors from Qt's existing shaped glyphs.
Complex text and selections retain Qt's original painter. Native Windows DPR 2
measurements show maximized left/right median Paint dispatch intervals improving
from about 37/33 ms to 20–21/17–18 ms; these are event timings, not presented frames
or a guarantee of stable 60 FPS. See [release validation](docs/ela-migration.md#03115-sidebar-rendering-performance).
Release 0.31.14 makes the outer Context sidebar resize the editor and background
continuously while preserving user width, reversal and floating/redocking behavior.
The left and right sidebars use a local 120 Hz target clock with unchanged 255/300 ms
durations. Actual paint cadence depends on rendering load; native high-DPI maximized
windows do not reach 120 FPS. The clean formal package records its exact release
commit and tag; the rendering improvements above are introduced in 0.31.15.
Release 0.31.13 restores the visible ZeroSlack name and version at the top left,
beside the workspace icon strip. The app identity stays visible when files change
and shares the title bar with workspace icons and window controls without overlap.
Release 0.31.12 refines workspace icon switching, Files/Design navigation and the
icon-only More toolbox with hover names and persistent pinning. It also fixes
sidebar toggling, splitter space allocation, navigation teardown during theme changes,
and bounded atomic-save recovery for transient Windows read leases while preserving
external-change conflict checks.
Context floating windows use an Ela frameless shell with a title, optional Fit and Close.
Dragging the title moves the window or docks it in the sidebar/bottom area; double-click
maximizes or restores it. Module diagrams remove the section collapse arrow, breadcrumb row
and full-view icon, retain Fit and mouse-side-button navigation, and use a borderless canvas.
Ela handles DPI-scaled edge resizing. The shared temporary editor uses the
same floating host; old whole-Context floating layouts migrate to individual windows.
Source-editor wallpaper retains its theme background. Workspace Hub and its dedicated
background refresh pipeline are removed; legacy Hub layout records are discarded during
session restoration. Independent panels and shared cross-application contracts remain.
Editor backgrounds offer Resting,
Peekaboo, Balancing and custom images, with global opacity settings and a None option.
The image stays fixed behind source text in normal, folded, split and floating views.
Context floating windows use
ElaWidget for window controls, hit testing and resizing, with window-scoped Ela Acrylic
that follows the application theme. Unsupported systems and disabled transparency use
an opaque fallback; content, pinning and workspace ownership retain their existing behavior.
Module block diagrams show the current top and all descendants, with dashed unreachable
instances, depth-based colors, hover feedback and synchronized double-click/source navigation.
The full hierarchy remains visible while inactive branches fade. Fit lives in the panel
header; search, fold controls, zoom buttons and the more menu are removed. Context panels
tile vertically in the sidebar and horizontally in the bottom area, with adjustable dividers
and persistent sizes. Ela's hosted-tab extension handles
tab drag/drop, split targets and floating editor windows. Closing a floating container
returns its tabs; closing a tab retains unsaved-document confirmation. Context floating
windows use ElaWidget and hosted drag handles. The application retains split layout,
document lifetime and workspace ownership. A permanent title-bar icon strip shows
every open workspace, highlights the active one, and scrolls when space is limited.
Tooltips identify names, full paths and unsaved changes; right-click or middle-click
closes the chosen workspace through its normal unsaved-document review.
Switching retains live buffers, the active file,
cursor and scroll positions. External/untitled files carry a TEMP label and remain
available across switches. Their analysis, instance binding, session membership and
crash recovery are isolated from the active project. Source files can also be opened
via application arguments. Opening a workspace expands the navigation sidebar.
Files and Design appear above search, Design Top entries carry a bold TOP marker,
and Design refresh is available in the tree's context menu. The empty editor area
uses the selected tab's surface color. Project/Settings icons remain in the expanded sidebar.
Right-side tool icons open their view, and clicking the active icon hides the sidebar.
More opens an icon-only grid of registered tools, named by tooltips, with independent controls for keeping each
tool in the rail; these preferences persist across workspaces and application restarts.
Formal Ela packaging requires a clean source tree and matching generated application version.
Existing classic user settings remain separate. See
[Ela migration and validation](docs/ela-migration.md).

## Current goal and open work

Maintain a focused SystemVerilog editor with Tree-sitter structural editing and Slang semantic
authority. Provider-based Context Workspace, live insights
and the AI CLI (read-only queries plus explicit-file formatting) are implemented. Native documents and external application
data remain with their owners. Context content is placed by the user: sections stack in the
sidebar, and detachable views, including the shared temporary source editor, open in Ela
floating windows with workspace geometry memory. Each floating window has one title bar for
the resource name, optional Fit and Close; title dragging handles movement and docking.
The Context dock container no longer floats. Legacy floating
dock layouts migrate to individual windows. Insight sections render the same view
their full view uses and stay pinned to the target the user chose.

Native context floating windows request Windows 11 Desktop Acrylic. Their background opacity
setting changes the tint only, leaving text and icons opaque. Unsupported systems, disabled
transparency, high contrast and battery saver use the theme's solid background.
Floating panels, lists, text previews and graph canvas backgrounds share that surface; docking
restores ordinary backgrounds while retaining graph content and selection.

Future usability work addresses one concrete workflow at a time. No whole-window redesign is
scheduled. Released changes and their acceptance results live in the Git history alone.

### Context-panel simplification — implemented 2026-09-22

状态：17 项纳入 0.31.0，Ela 构建和 26 项针对性回归通过。验收边界与既有 smoke 失败见 [模块框图与停靠改造](docs/module-diagram-modernization.md)。

1. 删除上下文图表面板中的 `Follow Editor` 控件及跟随模式切换功能。
2. 删除同一工具行的 `Pin`／`Pinned` 控件及其独立开关状态。
3. 模块框图画布占满工具栏之外的可用视图，随窗口放大、最大化及面板尺寸变化自适应。
   图形保持比例与紧凑节点布局，合理适配视口，消除固定内容尺寸和冗余边距造成的大面积空白。
4. 删除模块框图工具栏中的放大（`+`）与缩小（`−`）按钮，保留鼠标滚轮缩放。
5. 删除模块框图的搜索功能，包括搜索按钮、实例／模块搜索框及关联搜索逻辑。
6. 删除模块框图更多（`…`）下拉菜单及其中全部功能：`Jump`、`Focus`、`Set Top`、
   `Open in Temporary Editor`、`Export Graph…`、`Depth` 调整和 `Show unresolved` 开关。
   一并移除菜单入口及模块框图专用关联逻辑。
7. 重新设计模块框图面板顶栏，将 `Fit`（适配视图）按钮移至顶栏。
   结合上述功能删减整理标题、当前模块信息与必要操作，减少多层工具行及冗余空白。
8. 模块框图默认显示当前顶层及其全部子模块，不限制层级；不包含工作区中未被该顶层实例化的模块。
9. 不可达模块保留在图中，使用虚线边框标识。
10. 重新调整模块配色，以层级为着色依据，同一层级的模块使用同一种颜色。
11. 鼠标悬浮模块时，通过高亮或轻微放大提供反馈。
12. 双击模块时，框图定位到该模块，代码编辑区同步跳转到对应模块源码。
    该图内导航与源码联动独立于第 6 项删除的下拉菜单入口。
13. 跳转后仍显示顶层模块，但将其虚化，保留层级上下文并突出当前目标模块。
14. 鼠标侧键支持模块浏览历史的回退与前进，并保持框图和代码编辑区的跳转联动。
15. 移除模块节点上的向下折叠三角和向右跳转三角图标。
16. 更换模块悬浮时的手形光标，暂定使用标准箭头，配合模块高亮提供交互反馈。
17. 悬浮窗支持拖入侧栏或底栏停靠；同一区域中的多个面板可并行平铺、同时可见，
    并通过拖动分隔条调整各面板的尺寸与空间比例。

面板保留显式目标并接收语义更新；完整视图沿用该目标。旧 Follow/Pin 状态不再读取，旧停靠布局默认恢复到侧栏。

### Pending UI refinement — requirements synchronized 2026-09-11

弱边框部分已在 v0.25.8 实施（见该版本的提交）；其余内容仍为候选。当前不新增动效。

**弱边框与表面层级**

- 用轻微背景明度差区分区域：编辑区最亮，侧栏和底栏略暗；沿用现有主题、布局及各专用图表逻辑。
- 固定面板保持连续、平坦，减少框中框和密集分隔线，仅在必要的调整尺寸边界保留弱分隔线。
- 浮窗使用轻微描边和柔和短阴影；不得恢复圆环菜单透明窗口的 Windows 矩形阴影。
- 选中行使用低饱和强调色，普通行保持统一背景。
- 已查看侧对话参考图，仅采纳表面层级和弱边框方向。Project/Settings 继续遵循当前图标入口规则，图表内容仅为示意。参考图本地路径：`C:/Users/14971/.codex/generated_images/01a08fac-ef9b-7631-8600-2494f37b4d37/exec-cb77852e-9d66-4423-a56d-cc2388ebbf86.png`。

**动效按场景管理**

时长、曲线、中断方式、减少动画规则和验证状态统一维护在
[动效场景规格](docs/control-style-consolidation.md#动效场景规格2026-09-20)。
原先的建议时长不再作为另一套规格。当前仅维护 Ela 正式包。
Ela 0.29.39 的左右栏、底栏和右栏区块使用共享合成过渡。图标不缩放、不弹跳；
代码输入、导航、光标、滚动、图表拖动和连续缩放不等待装饰动画。
ZeroSlack 的 `--no-ui-animations` 关闭已接入的侧栏、底栏、Context、页面切换和起始页动效；
部分 Ela 控件内部动效仍独立运行，不能视为所有动效或系统减少动画偏好的统一开关。

### Remaining validation

`ZEROSLACK_ENABLE_ELA=ON` builds the separate Ela application. Version 0.29.25 migrates
eight basic control types at 60 creation sites. The 0.29.26 development build adds
tree rendering and tab bars at 19 creation sites, including the initial Designer editor tab group.
Document close confirmation, split/move operations and tree item models retain their existing
controllers. The 0.29.27 development build adds 117 specialized toolbar/form control
creation sites and Ela radio buttons. Diagram rendering, transactions and undo remain
unchanged. Version 0.29.28 adds Ela inputs and action buttons to common dialogs,
the editor find/replace bar, Peek and floating-panel controls. Qt still owns modal
results, cancellation and native window frames. Version 0.29.29 adds Ela menus and
list/table rendering, including command results and settings shortcut tables. Qt retains
action ownership, item models, editing delegates and keyboard behavior. Native file
pickers and custom radial menus remain unchanged.
Version 0.29.31 adopts ElaAppBar for the main title layout and window buttons. The
host retains native snap/resize handling and unsaved-document close decisions;
the title path menu and sidebar toggle remain available. ElaWindow is not used.
Version 0.29.32 moves the left Project/Settings/sidebar controls, right context rail
and bottom panel buttons to ElaToolButton. QAction state, repeat-click collapse,
context menus and Problems/Activity badges retain their existing behavior.
Version 0.29.33 adopts ElaScrollArea for settings, stacked panels and detail/image
viewports, and ElaPlainTextEdit for read-only logs, diffs, recovery and Peek content.
Host fonts, text palettes, selection/copy, document data and scroll positioning remain
under Qt and the existing controllers; the code editor keeps its specialized implementation.
Version 0.29.34 adopts ElaText for common headings, descriptions, state labels and
form captions. Host typography, semantic/disabled colors, selection, links and
mnemonic buddies retain their Qt behavior. Workspace Configuration now also uses
ElaScrollArea with viewport-aware sizing of its nested lists and tables.
Version 0.29.35 moves the complete left sidebar into ElaNavigationBar. Its native
display-mode animation controls opening and closing; a documented content-host
extension lays out the existing Project/Settings header and Files/Design views.
The Qt dock remains the workspace layout slot, with one size synchronization at
transition completion. Dragged width, interrupted transitions and Ctrl+1 are retained.
Version 0.29.36 reduces sidebar resize overhead: Ela applies its animated width once
per value, and the editor reuses diagnostics and semantic highlights when the visible
document range is unchanged. Scrolling, edits and newly exposed lines still refresh.
Visible text also uses a bounded Qt layout cache to reduce repeated glyph shaping.
Version 0.29.37 separates sidebar presentation from live document layout. Ela owns
the display modes and transition contract; Windows DirectComposition animates two
unscaled temporary surfaces at the desktop composition cadence. The live editor
resizes only at transition boundaries. Input settles the transition before delivery,
and snapshots are released afterwards. Device creation is warmed on a worker;
unsupported or unready graphics use the same layout-isolated raster fallback.
Version 0.29.38 fixes the sidebar handoff: the native visual now overlays the host
directly, allowing Qt to paint the final layout and focus before it is detached.
Snapshots include the complete Ela sidebar background and border, including when
opening from a collapsed bar, to avoid switching appearance at the endpoint.
Version 0.29.39 shares this compositor with the right Context sidebar, bottom drawer
and collapsible Context sections. Snapshots translate and clip without scaling text
or resizing the editor every frame. The bottom button bar stays fixed. Reversals
continue from the current position; different panels settle the previous transition
before starting. Classic keeps its existing behavior, and restored layouts apply immediately.

Version 0.29.30 adds interruptible Ela wheel scrolling to settings and Workspace Hub,
tree expansion transitions to Files/Design/Workspace Hub, and horizontal tab scrolling
without changing the selected document or its close/split controllers. Pixel-based
touchpad scrolling is applied directly; scroll ranges remain immediate.
The editor, window management and specialized diagram models/canvases remain in place.

Ela is the sole UI backend. Theme initialization retains both ElaWidgetTools and
`RoundedIcons::Style`; editors, radial menus and specialized diagrams keep their
application-owned drawing. See [control ownership](docs/control-style-consolidation.md).
`scripts/package-release.ps1` requires the maintained Ela configuration.

Every check that has never been run on a real desktop is tracked in
[unverified manual checks](docs/unverified-manual-checks.md): native frame measurements,
multi-monitor and cross-screen dragging, consecutive restarts, the sidebar stack gestures,
document-bound tab interaction, the temporary editor comparison, the two
semantic-availability checks, and native appearance of the consolidated button/checkbox states.
Windows edge dragging and mixed-DPI multi-monitor behavior remain
the oldest open items; keyboard snapping and title-bar mouse operations already have regression
coverage.

### Maintenance rules

- Select one specific usability issue before starting another implementation slice.
- Keep this README, the manual and package metadata aligned with `VERSION`.
- Classify first-party sources under `src/` and keep CMake and source-policy checks aligned.
- Remove superseded local build/package outputs; keep the active Release build, current release
  evidence, toolchain inputs and referenced test fixtures.
- Preserve semantic ownership, generation checks and read-only query boundaries and explicit-file write guards.
- Run tests relevant to changed behavior; record the configuration and date.

## Documentation

ZeroSlack is licensed under [Apache License 2.0](LICENSE). Third-party components
and their licenses are recorded in [third-party notices](THIRD-PARTY-NOTICES.md).

The repository keeps eight documents. This README is the entry point; the other seven are:

| Document | Holds |
| --- | --- |
| [用户手册](用户手册.md) | Every user-facing interaction, shortcut and edge case (Chinese) |
| [Architecture](ARCHITECTURE.md) | Ownership, threading, extension constraints, repository layout, visual system |
| [AppSuite integration](docs/suite.md) | `suite-app/v1` protocol, visual contract, implemented workflows and application ownership |
| [Integrations](docs/integrations.md) | Read-only CLI and external application boundaries |
| [Unverified manual checks](docs/unverified-manual-checks.md) | Checks never run on a real desktop |
| [Kernel view continuity](docs/kernel-view-continuity-implementation.md) | Baseline, implementation scope and validation of the 0.29.19 view-state work |
| [Control style consolidation](docs/control-style-consolidation.md) | Current control ownership, motion boundaries and remaining native checks |

Historical acceptance logs and superseded status reports are intentionally
kept out of this current-facts document. Released changes are recorded in the Git history:
`git log` for the change itself and `git show <tag-or-commit>` for the acceptance results
recorded with each release.
