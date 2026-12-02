"""Render the application's actual FSM scene offscreen and exercise editor source links."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--build", required=True, type=Path, help="CMake build containing fsm_graph_review")
parser.add_argument("--output", required=True, type=Path)
parser.add_argument("--reference-runtime", type=Path, help="compatible unmodified ZeroSlack runtime")
parser.add_argument("--rtl-copy", type=Path, help="optional local copy of the 31-file EtherCAT RTL project")
args = parser.parse_args()
fixtures = Path(__file__).resolve().parent
tree = fixtures.parents[1]
build = args.build.resolve()
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)
profile = out / "profile"
profile.mkdir(exist_ok=True)
cfg = json.loads((build / "managed-test-config.json").read_bytes())
runtime = (args.reference_runtime or build).resolve()
exe = build / "fsm_graph_review.exe"
if args.reference_runtime:
    loader = out / "reference-probe"
    loader.mkdir(exist_ok=True)
    exe = Path(shutil.copy2(exe,loader))
env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_SCALE_FACTOR="1",
           QT_PLUGIN_PATH=str(Path(cfg["qtBin"]).parent / "plugins"),
           ZEROSLACK_MANAGED_SETTINGS_ROOT=str(profile), TEMP=str(profile), TMP=str(profile))
env["PATH"] = os.pathsep.join([str(runtime), cfg["qtBin"], cfg["compilerBin"], env["PATH"]])

cases = [(name, fixtures / (name+".sv"), name, signal, []) for name,signal in [
    ("controller","ns"),("ordinary","ns"),("single","cs"),("partial","state"),
    ("conditional","cs"),("no_reset","cs"),("gated_reset","state")]]
cases += [("current",fixtures/"controller.sv","controller","cs",[]),
          ("repo",tree/"test_sv/test_symbols.sv","top","next_state",[])]
if args.rtl_copy:
    copy = args.rtl_copy.resolve()
    source = copy / "pdi_uc.sv"
    inputs = sorted((p for p in copy.glob("*.sv") if p not in (source,copy/"fsm_review_pdi.sv")),
                    key=lambda p:(p.name != "esc_packages.sv",p.name))
    cases.append(("pdi",source,"pdi_uc_bus_interface","pdi_uc_bus_interface_state",inputs+[fixtures/"pdi_elaboration.sv"]))

runs = []
for key,source,module,signal,extra in cases:
    command = [str(exe),str(source),module,signal,str(out/key),*(str(p) for p in extra)]
    with (out/(key+".log")).open("wb") as log:
        subprocess.run(command,env=env,cwd=profile,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=90)
    report = json.loads((out/(key+".json")).read_bytes())
    libraries = [Path(p).resolve() for p in report["libraries"]]
    if len(libraries) != 3 or any(lib.parent != runtime for lib in libraries):
        raise RuntimeError(f"Unexpected application runtime for {key}: {libraries}")
    runs.append(dict(case=key,command=command,sourceSHA256=hashlib.sha256(source.read_bytes()).hexdigest(),
                     nodes=report["nodes"],edges=report["edges"],clicks=len(report.get("clicks",[]))))
    print(key,report["nodes"],report["edges"],len(report.get("clicks",[])),flush=True)
manifest = dict(platform="offscreen",theme="Light",width=1040,height=670,runtime=str(runtime),
    libraries={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in libraries},runs=runs)
(out/"manifest.json").write_text(json.dumps(manifest,indent=2),encoding="utf8")

