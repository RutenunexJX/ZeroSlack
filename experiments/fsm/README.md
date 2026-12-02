# FSM graph review

These fixtures exercise the editor’s **Show State Transition Graph** action, the semantic report, the Qt graph scene and navigation to an assignment. Each output includes the original scene rendered to PNG and the reported transitions in JSON. A Qt mouse click on each visible edge label records the actual editor cursor.

Build `fsm_graph_review` with the project's Windows Qt test configuration. From the experiment worktree, these commands use the adjacent configured binary and evidence directories.

```powershell
cmake --build ../fbuild --target fsm_graph_review
python experiments/fsm/render.py --build ../fbuild --output ../fsm-review/local-review
python experiments/fsm/verify.py ../fsm-review/local-review 3
```

The renderer selects the Qt offscreen platform, an isolated settings directory, the Light theme and a 1040 × 670 output. Add `--reference-runtime <runtime-directory>` to render the same sources using the compatible 0.35.24 application libraries. Use a separate output directory for each runtime. The manifest records the loaded libraries and their hashes.

| Input | Evidence |
| --- | --- |
| [controller.sv](controller.sv) | Nested branches, later assignments, register-update priority and reset in the second arm. Both `cs` and `ns` open the graph. |
| [ordinary.sv](ordinary.sv) | Conventional two-process control. |
| [single.sv](single.sv) | Direct register update, ternary assignment and runtime-dependent target. |
| [partial.sv](partial.sv) | Known outer condition and unresolved wildcard selection. |
| [conditional.sv](conditional.sv) | Reversed state comparison combined with another predicate. |
| [no_reset.sv](no_reset.sv) and [gated_reset.sv](gated_reset.sv) | No unique reset state. |
| [Repository RTL](../../test_sv/test_symbols.sv) | Existing FSM with package-declared states. |

Optionally pass `--rtl-copy <directory>` containing the complete 31-file EtherCAT RTL copy. The renderer adds [pdi_elaboration.sv](pdi_elaboration.sv) to instantiate the PDI controller with concrete parameters. The JSON includes both read and write controllers. The PNG and editor clicks use the write controller.
