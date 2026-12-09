Release 0.35.29 lets you drag a workspace tab from the title bar onto a DeskGrid map to link that workspace. Dragging an inactive tab leaves the current editor open. Dropping or cancelling preserves unsaved edits.

Release 0.35.28 distinguishes HDL files in case-sensitive Windows directories and reports changes to parameter defaults in Semantic Diff. Design reuses counts for shared module subtrees. This release also fixes independent port and instance alignment, block-comment highlighting, package import insertion and whole-word search.

Release 0.35.27 preserves the window size and unsaved tabs when switching workspaces. It improves editor navigation, workspace switching and Activity updates in multi-project sessions.

Release 0.35.26 adds state transition graphs for the selected elaborated instance. Select a transition to open its assignment in the source. The graph distinguishes conditional reset outcomes and recognizes equality and inequality tests.

Release 0.35.25 organizes Settings into Appearance, Editor and General. Existing custom keyboard bindings are preserved. Editing a search invalidates its replacement preview immediately. File monitoring resumes after a containing directory is replaced and preserves unsaved edits.

Release 0.35.24 retires the embedded xIPs browser and asset synchronization adapter. Existing HDL files, local template inputs and project receipts remain available in their original directories. Wave blocks use the bundled Tickx editor.

Workspace search, completion, template inputs, source navigation and signal feedback use the updated editor and semantic indexes. DeskGrid can open a dedicated workspace and restore its editing state when a node is expanded again.

Release 0.35.23 preserves the order of adjacent empty template inputs, keeps mirrored input in a single undo step, and speeds up large multi-cursor edits. Header include checks now recognize mutually exclusive conditional branches.

Release 0.35.22 restores cached workspace analysis and Design top-module candidates on reopen. Activity shows the number of source files processed. Signal Trace shares analysis across equivalent instances, and local edits reuse unaffected results. Opening a workspace with an older cache rebuilds it once.

Release 0.35.21 fades the welcome page as the restored workspace becomes available for editing. Files and Design animate manual expansion and collapse, including immediate reversal. Searches and restored tree layouts apply immediately. Both transitions follow the animation settings.

Release 0.35.20 adds /zsgroup to place related signals in named QuestaSim waveform groups. Select a module with /signals to insert its declarations using the original names. The slash menu lists templates and blocks under separate headings.

Release 0.35.19 adds /signals and /parameters with a shared searchable module picker, parameter configuration and declaration preview. Generated source preserves types and dependencies and supports one-step undo. Bundled /timescale, user overrides and hidden states remain available. Embedded component versions remain unchanged.

Release 0.35.17 restores normal editor scrolling after deleting an embedded block, simplifies double-click semantic cards with editor-matched typography, and keeps Ctrl definition previews complete and stable when switching symbols. Embedded component versions remain unchanged.

Release 0.35.15 updates stale reviewed-source identities and the retired linked-preview regex inventory. Source-policy checks and all 246 execution-policy contracts pass with the original mutation checks retained. Embedded component versions remain unchanged.

Release 0.35.14 fixes editor clicks moving the viewport toward the start while leaving the cursor at the clicked source position. Clicks, double-clicks and selection dragging preserve the viewport with embedded blocks, Clean mode and folded code. Diagnostic navigation and cross-block keyboard navigation retain their behavior. Embedded components remain unchanged.

Release 0.35.13 lets the source editor scroll while the pointer is over an embedded block preview, including text, code, references, images and Wave. Code, blocks and gutter markers move together. Edit mode and standalone pages retain their controls; folded views retain row-based scrolling and active block views preserve fine pixel deltas. Embedded components remain unchanged.

Release 0.35.12 places block icons and ordinals between source line numbers without widening the gutter. Blocks can move directly up or down within the gutter, including Clean and collapsed modes. Ctrl-drag copying, cancellation, read-only guards and undo/redo retain their validated behavior. Embedded components remain unchanged.

Release 0.35.11 unifies sidebar, bottom-panel and floating-drawer surfaces with a neutral palette, removes redundant tab decoration, and keeps Problems filters compact. Functional acceptance is retained with two reproduced baseline test failures recorded separately; formal build, layout and package verification have their own evidence. Embedded components remain unchanged.

Release 0.35.10 aligns view-mode controls with the main editor and groups mode, simulation and workspace actions, with overflow access in narrow windows. Design merges a unique trustworthy module into its file row while preserving declaration navigation, independent source/simulation tops, multiple definitions and actual instance hierarchy. Functional acceptance is retained with separate formal build and package verification.

Release 0.35.9 makes sidebar and bottom-panel tool surfaces continuous, unifies Files and Design styling, separates instance hierarchy from supporting files, and fixes category double-click expansion and accessible row invalidation after collapse. Functional acceptance is reused from the verified candidate; formal build, layout and package evidence are recorded separately. The reported resize black-line issue remains unresolved and is deferred by the user. Embedded component versions are unchanged.

Release 0.35.6 adds cross-file block movement, independent copies and cut/paste, named appearance presets, gutter placement, and editable Wave blocks using the accepted Tickx 0.15.10 component. User templates can be managed without recompilation; built-in code templates are cleared. The left add menu restores Files and Design. Functional acceptance is retained with separate release build and package evidence. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.5 persists validated semantic workspace results, filters Design hierarchy to real instances, and separates selection from source navigation. Context menus and nested module diagrams share lightweight snapshot queries; instance parameter and port editing retain read-only and stale-source guards. QuestaSim waveform palettes are restored, and bottom tabs use a single compact shape. Functional acceptance combines valid prior results with targeted repairs and rechecks; release-specific build and package verification retain their own identities. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.4 restores nested module diagrams and reorganizes Design roots, unifies dock tabs and sidebar icons, reduces the welcome page to recent workspaces, and improves Settings contrast. Inline blocks support shared editing, appearance settings, drag-out pages and gutter reattachment; Pinloom references validate capabilities before opening. Functional acceptance is retained with release-specific build and package checks. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

ZeroSlack v0.35.29 Windows package

Release 0.35.3 aligns tab contents and smaller close marks, removes welcome animation resources, moves Run and simulation settings into the title row with the top selected in Design, creates untitled Markdown/block documents until first save, restores module block diagrams, removes redundant panel collapse controls, and gives floating windows visible borders. Scoped GUI and real Questa evidence is retained; the known baseline native drag-release failure remains recorded. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.2 makes left-region tabs compact: only the selected tab shows its name; inactive tabs show icons, and the selected blue marker is removed. Closing, movement and restoration retain the accepted behavior. Scoped acceptance covers seven registered checks and native 100%, 150% and 200% interaction evidence; the known baseline synthetic drag-release failure remains recorded. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.2 and the independent asset adapter 2.14.2.

Release 0.35.0 runs simulation from the selected testbench and resolves its compilation dependencies automatically. Main, left, right and bottom hosts share movable tabs; code, Markdown and block views share document content, while PDF tabs provide read-only viewing. The left host can create Markdown and block documents. Simulation duration is controlled by the testbench. Acceptance reuses the recorded full run plus successful targeted repairs and actual GUI/Questa checks; nine policy-restricted tests remain unverified. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.1 and the independent asset adapter 2.14.2.

Release 0.34.0 adds slash-triggered templates and inline text, image and reference blocks in the code editor. Templates become ordinary source code; blocks remain in associated files and block-only saves preserve source bytes and modification time. Ctrl+Space retains Symbols and Commands. Scoped acceptance combines 241/246 original results with successful targeted retests for 246 effective passes; this is not a new full-regression run. Suite SDK/Runtime remains 1.0.2, native xIPs 2.16.1 and the independent asset adapter 2.14.2.

Release 0.33.6 removes the New TB editor action, New testbench context action, Create Demo TB action and their dedicated generation workflow. Existing and handwritten TBs, ordinary templates, formatting, TB selection and simulation remain available. The accepted pre-version candidate passed 245 tests; 10 policy-restricted entries were not launched, with no actual failures or timeouts. SDK/Runtime remains 1.0.2; xIPs native 2.16.0 and asset adapter 2.14.2 are retained.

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

Release 0.32.3 fixes module-scope driver insertion and adds F24 template
authoring, nested editing regions and mixed code slots in the existing editor.
Locked mode protects fixed code; undo/redo and saved nesting retain boundaries.
Slots reuse structural indentation, incompatible candidates do not consume the
result limit, and template popups shrink with their results. SDK/Runtime stays
1.0.2 and embedded xIPs stays 2.14.2.

Release 0.32.2 keeps only simulation templates in Templates completion and
fixes Enter insertion from the ordinary Templates category. Both entry paths
share document and catalog guards. Simulation slots, undo/redo and user data
remain supported. SDK/Runtime stays 1.0.2 and embedded xIPs stays 2.14.2.

Release 0.32.1 provides ZeroSlack-owned simulation templates, @-filtered
Ctrl+Space completion, compact results, scoped inputs and local commands.
Explicit package-asset synchronization supports versioned saves and recovery
of project references without duplicate versions. Simulation events appear in
the bottom panel. zeroslack-cli format supports shared editor check/write modes.
SuiteApp SDK/Runtime remains 1.0.2. Embedded xIPs is 2.14.2 with an isolated
asset adapter runtime. Existing TBs and disabled enum/value assistance remain.

Release 0.31.28 integrates the complete SimDock 0.6.1 workbench into ZeroSlack: projects, stimulus and Timing editing, Checks, Questa execution, waveforms and existing data compatibility. The `simdock` Suite provider now belongs to the ZeroSlack process. The title bar also tracks actual editing intervals, persists the total across restarts and provides Reset without adding an editor row. Old SimDock repositories and packages remain archived.

Release 0.31.27 hardens document saves, workspace sessions, delayed source
navigation and Suite context identity. File actions preserve the confirmed
source generation across Save All, reject incomplete directory enumeration,
and explicitly report partial disk commits. The accepted R1-R6 changes retain
SuiteApp SDK 1.0.1 and the pinned native components. The SDK multi-instance
unregister limitation remains open; no unmeasured performance gain is claimed.

Release 0.31.26 enables SuiteApp SDK 1.0.1 for GUI providers and CLI context resolution. Open documents, including empty unsaved text, remain authoritative for source previews. Package metadata records the compiled SDK capabilities.

Release 0.31.25 corrects RTL source identity and current-file diagnostics,
reuses diagnostic projections, and guards read-only editor commands and stale
shared-document selections. Workspace scanning validates native-watch handoff,
repairs file/directory registration changes, and prunes junction cycles without
hiding acyclic aliases. Scoped replacement rejects out-of-scope stale previews.
R3–R6 scoped acceptance and two complementary reviews are complete. Performance
samples describe the recorded development builds, not every project or this
formal package. Excluded private fixtures remain out of scope; SDK 1.0.1 was enabled in 0.31.26.

Release 0.31.24 unifies insertion and exclusive file creation, immutable source
previews and token-based navigation. Failed jumps preserve navigation history;
template mirroring respects the owning view and edit transaction. Semantic
members and relationships bind to actual declarations and concrete access paths.
Stable IDs use zsym-v2, exact IDs use zexact-v1, and CLI cache schema 5 rebuilds
older caches. Integrations retaining old IDs must scan again and refresh them.
The accepted R1/R2 scope retains documented baseline failures and unavailable
fixtures. Earlier development timings are not measurements of this package.

Release 0.31.23 protects document identity across saves, recovery and file-tree
operations. Rollback respects edit ownership; recovery records are isolated by
process session, and configuration commits reject stale drafts. Pending workspace
sessions and failed undo retain recovery paths. Batch edits reuse source offsets,
semantic decoration work is bounded, and CLI input/output contracts stay aligned.
The ten-item delivery passed scoped acceptance. Existing baseline failures and
excluded private fixtures remain documented; development performance samples are
not measurements of every project or of this repackaged binary.

Release 0.31.22 reduces repeated document, recovery, search, formatting and
template work. Document identities survive path alias changes; transactions
preserve logical text coordinates and monotonic revision checks. Workspace
settings drafts are retained, and invalid configuration or Pinloom link data is
protected from writes. All 17 AR-12 through AR-28 items completed review and
targeted validation; existing full-suite failures and unavailable private
fixtures remain documented. Performance evidence describes its measured
development builds, not desktop frame rates or every project.

Release 0.31.21 separates Documents and Semantic runtime libraries from the UI;
the CLI no longer depends on Widgets or Ela. Editor views share document parsing.
Graph reports and target validation use one background session. Common document
commands, edit transactions, popup navigation, Ela flow layout and animation
policy replace duplicate implementations and retired queues/compositor code.
The accepted development measurements improved three-view event responsiveness;
single-view completed-work time remained about 2.4-2.6% above baseline. These
measurements do not describe desktop frame rates or every real project.
Both libzeroslack_documents.dll and libzeroslack_semantic.dll are required and
included alongside libzeroslack_core.dll.

Release 0.31.20 unifies semantic requests and publication, reuses validated
workspace states within a bounded budget, and cancels obsolete Slang work.
Directory/watch, Design, search and editor updates avoid unnecessary synchronous
work. Cancellation and workspace switches preserve request completion and watch
ownership. Five paired runs of a generated 1,026-file workspace measured complete
readiness at 15–16 seconds, revisits at about 1.9 seconds and peak private memory
at 3.13 GiB (medians); real project costs vary. True semantic changes still need
full ordered compilation. Ordinary key medians increased by 2–3 ms and first
visible Design readiness by about 0.10 seconds.

The SimDock 0.6.1-derived simulation implementation belongs to libzeroslack_core.dll.
The package does not require SimDock.exe, simdock-workbench.dll or SimDockEla.dll.
The retired graphical stimulus editor and its private components/wave payload
are not shipped. Questa waveform viewing and the independent Tickx application
remain available; xIPs retains its component and private runtime. See
simdock-source.json and build-info.json for this build's exact identities.
SuiteApp SDK registration, when compiled in, advertises the ZeroSlack source
provider and the compatible simdock URI/action provider in the same process.
The editor and simulation workbench remain available without Suite Runtime.

Ela is the maintained UI backend. Launch ZeroSlack.exe. The fixed package directory is
ZeroSlack-win64. Consult build-info.json for the product version, release
channel, base commit, branch and dirty source state. An explicitly requested
working-tree formal package has dirty=true and releaseTag=null. Packaging does
not create commits or tags; a tag is recorded only when it identifies clean source.

Release 0.31.18 improves structural indentation for module parameter/port lists,
incomplete or nested if/else, always and case constructs, and manual closing
delimiters and end/endcase/endmodule. Generated delimiter tracking preserves
continuation indentation and repeated-close behavior after undo/redo.

Release 0.31.17 fixes workspace-analysis handoff and reduces repeated document,
search-tree, catalog, Pinloom marker and semantic-query work. Diagnostic-only
updates reuse unchanged semantic data. Existing sidebar and docking behavior is retained.

Release 0.31.16 preserves Files tree selection and scrolling when returning from
Design. The bottom panel animates live editor/background geometry and retains its
preferred height through window resizing. Context views support sidebar drag-out,
left docking and horizontal placement beside Problems/Activity, preserving content
and saved sizes. Hotspot displays all seven roles without role checkboxes. Kernel,
Module, Hotspot, State and xIPs have distinct vector icons; the icon-only toolbox
retains hover names. This local replacement retains a recoverable copy of the
previous formal package as requested. Remote publication is a separate operation.

Release 0.31.15 reduces sidebar stutter in large high-DPI windows while keeping
the editor and background live throughout transitions. Text appearance, editing,
selections and workspace state are preserved. Native Windows DPR 2 measurements
show maximized left/right median Paint dispatch intervals improving from about
37/33 ms to 20–21/17–18 ms. These event timings are not physical display frame
rates and do not guarantee stable 60 FPS. The clean package records its exact
source commit, version tag and dirty=false in build-info.json.

Release 0.31.14 makes the outer right sidebar resize the editor and background
continuously, preserving widths, reversal and floating/redocking behavior. Left
and right transitions retain their 255/300 ms durations with a local 120 Hz target
clock. Actual painting remains limited by rendering load, especially in maximized
high-DPI windows; this is not a claim of 120 displayed frames per second.
The rendering performance improvements above are introduced in 0.31.15.

Release 0.31.13 restores the visible ZeroSlack name and version at the top left,
beside the workspace icon strip. Opening or switching files preserves this app
identity, with room for workspace icons and window controls in narrow windows.

Release 0.31.12 refines workspace icons, Files/Design navigation, sidebar toggling
and the icon-only More toolbox with hover names and persistent pinning. Splitter
allocation and navigation teardown during theme changes are fixed. Windows saves
recover from transient read leases with bounded atomic retries and renewed external
change checks; persistent locks and conflicts preserve unsaved local content.

Release 0.31.11 also fixes focused native-list teardown discovered by the xIPs
integration checks. Ela patch 28 keeps the view style alive until Qt finishes
clearing focus and destroying the viewport. The shared browser ABI remains p27.

Release 0.31.10 uses interruptible ElaDrawerArea transitions for the right sidebar,
bottom drawer and context-panel folding. Qt QSplitter now owns parallel-panel
resizing. Combo boxes restore Ela popup and indicator animations without blocking
selection or dismissal; ordinary views use smooth wheel scrolling and tree expansion
accepts new input immediately. Editor background caching reduces large-window
sidebar repaint cost. Menus use Ela's reveal while accepting input immediately.
Includes Ela patches 26-27 with unchanged MIT/OFL attribution. Embedded xIPs
requires the matching Ela patch-27 native browser ABI.

Release 0.31.9 adopts Ela sidebar display modes and overlay slides, and immediate
tab floating/merging through Ela's gesture routing. Context windows use ElaDockWidget
and Qt dock previews/animations instead of the 0.31.7 landing snapshot. Content state,
workspace ownership and parallel-panel sizes are preserved. Settings and bottom-panel
page switches use ElaCentralStackedWidget. The original circuit-Z icon is retained
with its two accidental transparent holes repaired. Includes Ela patch 25.

Release 0.31.8 uses Ela lists for completion candidates, ElaDialog for common input
and configuration windows, ElaContentDialog for confirmations, and ElaToolTip for
ordinary hover hints. Completion selection maps proxy/source indexes correctly.
Keyboard acceptance, cancellation, unsaved/conflict decisions and interactive symbol
cards are preserved. Tooltips wrap long paths without taking focus; dialog masks
are dismissed immediately on close. Includes Ela compatibility patch 24.

Release 0.31.7 previews floating-window dock targets without changing the editor layout.
Releasing the window transfers the existing content with a 200 ms snapshot transition;
text and diagrams move without per-frame scaling. Bottom context panels occupy their
own full-width row above Problems/Activity. Cancellation, interruption and fallback
preserve document, cursor, scrolling and undo state.

Release 0.31.6 fixes checkbox indicators after theme changes and refreshes Problems
when its drawer reopens or diagnostics arrive during the reveal animation.

Release 0.31.5 simplifies context-window title bars to the title, optional Fit and Close.
Dragging the title moves the window or docks it in the sidebar/bottom area; double-click
maximizes or restores it. Edge resizing remains available. Canceling a title drag restores
the previous dock visibility without moving or reconstructing the content.

Release 0.31.4 makes context windows frameless through Ela while preserving title-bar
controls, drag, DPI-aware edge resizing and workspace ownership. Module diagrams use
a borderless canvas, with the collapse arrow, breadcrumb row and full-view icon removed.
Fit, mouse-side-button history and source navigation remain available.

Release 0.31.3 replaces the former classic package with the maintained Ela application.
The executable, window title and shortcuts use the ZeroSlack name. Only the current
local package is retained; no backups or ZIP archives are produced. The existing
ZeroSlack/ZeroSlack-Ela configuration directory remains the storage identity so
settings, recent workspaces and sessions continue without migration.

Release 0.31.2 merges context-window titles and actions into a single Ela title bar.
The outer Context dock container no longer floats. The shared temporary editor now
uses the same Ela window, retaining pinning, navigation and document ownership.
Legacy floating dock layouts migrate to individual windows. Source-editor wallpaper
retains an opaque theme base instead of inheriting the generic transparent panel rule.

Release 0.31.1 removes the Workspace Hub summary panel, right-rail entry and
dedicated background refresh pipeline. Old Hub layout and view-state records are
discarded during session restoration. Independent source, analysis and Pinloom
panels, shared associations and the read-only suite-context CLI remain available.

Release 0.31.0 shows the complete module hierarchy, uses dashed unreachable instances
and matching colors at each depth, and synchronizes double-click navigation with source.
Fit is in the panel header; the old follow/pinned row, search, folding, zoom buttons
and more menu are removed. Context panels tile with adjustable dividers in both docks.
Editor backgrounds offer Resting, Peekaboo, Balancing, custom images and None under
Settings > Appearance. Opacity is global and saved with Apply Global. Backgrounds stay
fixed behind source text, including folded, split and floating editors. No ZIP is produced.

Release 0.30.3 uses ElaWidget for context floating windows and Ela's window-scoped
Acrylic material. Window controls, resizing and theme changes use the Ela path;
unsupported systems or disabled transparency fall back to an opaque background.
Pinning, content ownership and workspace behavior are preserved. Editor tab windows
and double-click symbol cards are outside this change. The current package includes the
Ela MIT license, Font Awesome license and all bundled local compatibility patches.

Version 0.30.2 adds Ela breadcrumbs and a compact toolbar to module block diagrams.
Nested module boxes size to their text and children, wrap with the viewport width,
and shrink when folded. Folding and navigation use instance paths. Source jumps
are separate from entering modules; the module instance table and inspector are removed.

Version 0.30.1 uses Ela's local hosted-tab extension for tab drag/drop, split targets
and floating editor windows. Closing a floating container returns its tabs to the
main window; closing a tab still checks locks and unsaved changes. Context floating
windows introduced ElaAppBar and hosted drag handles; 0.30.3 uses the ElaWidget shell.
Shared documents, undo, workspace
ownership and TEMP isolation remain application-managed.

The workspace picker shows full paths, unsaved markers and
per-workspace close decisions. Switching retains live buffers, the active file,
cursor and scroll positions. External/untitled files are marked TEMP, remain
available across switches and keep analysis, recovery and session ownership
separate from the active project. Saving writes back to the original file.
Source files can also be opened through application arguments. Project/Settings
icons remain only in the expanded sidebar; the collapsed title bar has the picker.
It includes all migration stages below, including the shared panel
compositor. Historical development-version labels describe when each feature was added.

Settings continue using the INI profile under Qt's AppConfigLocation for
ZeroSlack/ZeroSlack-Ela. The historical storage name is retained for compatibility;
renaming the executable does not reset or replace this profile. Workspace-local
files remain with their workspace.

Ela is the sole UI backend; retired backend selection and preview packaging
have been removed.

Ela controls: welcome page, settings, workspace configuration, navigation filters, Problems,
Activity and context panel controls. Existing window management,
editor, specialized diagrams and their data models remain in use.
The 0.29.26 development build also uses Ela tree rendering and tab bars.
Tree item models, unsaved-document confirmation and split/drag controllers are retained.
The 0.29.27 development build adds specialized toolbar/form controls and radio buttons.
Diagram renderers, transactions and undo are retained. Version 0.29.28 adds Ela inputs and
action buttons to common dialogs, editor search, Peek and floating-panel controls.
Qt retains modal results, cancellation and window frames. Version 0.29.29 adds Ela menus
and list/table rendering while preserving action ownership, item models, editing delegates
and keyboard behavior. Native file pickers and custom radial menus remain unchanged.
See build-info.json for the release channel.
Version 0.29.30 adds 160ms interruptible wheel scrolling to settings and Workspace Hub,
tree expansion transitions to Files/Design/Workspace Hub, and horizontal tab scrolling.
Precision touchpad scrolling is immediate. Document selection, close confirmation and
split ownership remain with the existing controllers.
Version 0.29.31 adopts ElaAppBar title layout and window buttons, keeping native
snap/resize handling, the title path menu, sidebar expansion and document close policy.
Canceling unsaved-document confirmation keeps the window open. ElaWindow is not used.
Version 0.29.32 adds ElaToolButton to the left navigation controls, right context
rail and bottom panel bar. Existing icons, action state, repeat-click collapse,
context menus and status badges are retained. Project remains icon-only.
Version 0.29.34 adds ElaText headings, descriptions, state labels and form captions,
preserving host fonts, semantic/disabled colors, selection, links and mnemonic buddies.
Workspace Configuration also uses ElaScrollArea with nested view height adaptation.
Version 0.29.35 hosts the whole left sidebar in ElaNavigationBar, including its
Project/Settings header and Files/Design content. Ela owns display modes, width
animation and inner layout; the existing Qt dock stores its workspace position.
Compatibility patch 16 documents the custom-content and interruptible-motion APIs.
Version 0.29.36 reduces repeated layout/presentation work during sidebar motion.
Compatibility patch 17 batches the animated width into one constraint update;
unchanged visible editor lines retain their diagnostic and semantic selections.
Visible text uses a bounded layout cache; scrolling out releases cached shaping data.
Version 0.29.37 uses Windows DirectComposition for sidebar transition presentation.
Ela retains display modes and timing; the live editor resizes only at boundaries.
Temporary images are never scaled and are released after the transition. Input
settles the layout first. Device creation runs in the background; the raster fallback
also avoids per-frame document layout. No additional UI runtime is bundled.
Version 0.29.38 paints the live layout and restored focus before detaching the
transition visual, which now attaches directly above the host's raster surface.
The complete Ela sidebar frame is captured so its background and border match
the live endpoint, including transitions started with a collapsed sidebar.
Version 0.29.39 reuses the compositor for the right Context sidebar, bottom drawer
and Context section folding. Content moves and clips without text scaling or
per-frame editor layout. The bottom button bar stays fixed; reverse clicks continue
from the current position. Different panels share one presenter, and restored
layouts apply immediately. Specialized graph and editor components are retained.
Version 0.29.33 adopts ElaScrollArea and read-only ElaPlainTextEdit for settings,
stacked/detail panels, Activity, Pinloom previews, diffs and recovery previews.
Existing fonts, palettes, selection/copy and document/scroll state are preserved.
The code editor remains specialized. Scrollbars appear only when needed.

The application links Qt and ElaWidgetTools dynamically. Keep the distributed
DLLs and platform plugins with the executable. Do not substitute another Qt
version: this Ela source uses private Qt 6.10.2 headers.

Licenses and exact Ela provenance/patches are under licenses/. See also LICENSE
and THIRD-PARTY-NOTICES.md. ElaWidgetTools is MIT; its unmodified Font Awesome
Free Solid 6.7.2 font is SIL OFL 1.1. ZeroSlack remains Apache-2.0.
