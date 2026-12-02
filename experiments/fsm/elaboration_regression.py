"""Run the product FSM report, editor action, Qt graph and source navigation offscreen."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile


def generated(shape):
    fast = """always_comb begin
      ns = cs;
      case (cs)
        IDLE: if (go) ns = RUN;
        RUN: ns = IDLE;
        default: ns = IDLE;
      endcase
    end"""
    slow = fast.replace("RUN", "ERR")
    if shape == "case":
        branches = f"case (FAST)\n  1: begin : fast\n    {fast}\n  end\n  default: begin : slow\n    {slow}\n  end\nendcase"
    elif shape == "loop":
        branches = f"for (genvar i=0; i<FAST; ++i) begin : fast\n    {fast}\nend\nif (!FAST) begin : slow\n    {slow}\nend"
    else:
        branches = f"if (FAST) begin : fast\n    {fast}\nend else begin : slow\n    {slow}\nend"
    return f"""module leaf #(parameter bit FAST = 0)(input logic clk, rst, go);
  typedef enum logic [1:0] {{IDLE, RUN, ERR}} state_t;
  state_t cs, ns;
  always_ff @(posedge clk) if (rst) cs <= IDLE; else cs <= ns;
  {branches}
endmodule
"""


def hierarchy(fast):
    return f"""module bridge #(parameter bit FAST=0)(input logic clk, rst, go);
  leaf #(.FAST(FAST)) u(.*);
endmodule
module top(input logic clk, rst, go);
  bridge #(.FAST({fast})) fast(.*);
  bridge #(.FAST(0)) slow(.*);
  bridge #(.FAST({fast})) copy(.*);
endmodule
"""


def reset_source(process):
    return f"""module machine(input logic clk, rst, go, force_err);
  typedef enum logic [1:0] {{IDLE,RUN,ERR}} state_t;
  state_t cs, ns;
  always_ff @(posedge clk) begin
    {process}
  end
  always_comb begin ns=cs; case(cs)
    IDLE: if (go) ns = RUN;
    RUN: ns = IDLE;
    ERR: ns = IDLE;
  endcase end
endmodule
"""


def comparison_source(condition, four_state):
    encodings = "logic [1:0] {IDLE=2'b00,RUN=2'b01,META=2'b0x,HIGH=2'b1z}" if four_state else "logic {IDLE,RUN}"
    extra = "else if (mark_x) cs <= META;\n    else if (mark_z) cs <= HIGH;\n    " if four_state else ""
    return f"""module machine(input logic clk, rst, done, go, mark_x, mark_z);
  typedef enum {encodings} state_t;
  state_t cs;
  always_ff @(posedge clk) begin
    if (rst) cs <= IDLE;
    {extra}else if ({condition}) begin
      if (done) cs <= IDLE;
    end else if (go) cs <= RUN;
  end
endmodule
"""


class Suite:
    def __init__(self, build, output):
        self.build = build.resolve()
        self.output = output.resolve()
        self.output.mkdir(parents=True, exist_ok=True)
        self.config = json.loads((self.build / "managed-test-config.json").read_bytes())
        self.results = {}
        self.name = ""

    def check(self, name, ok):
        self.results[self.name]["checks"][name] = bool(ok)

    def run(self, name, source, module="machine", signal="cs", instance="", top=None):
        self.name = name
        work = self.output / name
        work.mkdir(parents=True, exist_ok=True)
        file = work / (module + ".sv")
        file.write_text(source, encoding="utf-8")
        command = [str(self.build / "fsm_graph_review.exe"), str(file), module, signal, str(work / "graph")]
        if instance:
            command += ["--instance", instance]
        if top is not None:
            wrapper = work / "top.sv"
            wrapper.write_text(top, encoding="utf-8")
            command.append(str(wrapper))
        doc = self.invoke(work, command)
        self.results[name] = {"report": str(work / "graph.json"), "checks": {}}
        self.check("Qt offscreen", doc["platform"] == "offscreen")
        return doc, file

    def invoke(self, work, command):
        profile = work / "profile"
        env = dict(os.environ, QT_QPA_PLATFORM="offscreen", QT_OPENGL="software", QT_SCALE_FACTOR="1",
                   QT_PLUGIN_PATH=str(Path(self.config["qtBin"]).parent / "plugins"),
                   ZEROSLACK_MANAGED_SETTINGS_ROOT=str(profile), ZEROSLACK_PROFILE_ROOT=str(profile))
        env["PATH"] = os.pathsep.join([str(self.build), self.config["qtBin"], self.config["compilerBin"], env["PATH"]])
        for key in ("APPDATA", "LOCALAPPDATA", "USERPROFILE", "TEMP", "TMP"):
            directory = profile / key
            directory.mkdir(parents=True, exist_ok=True)
            env[key] = str(directory)
        result = subprocess.run(command, cwd=work, env=env, capture_output=True, timeout=55)
        (work / "run.log").write_bytes(result.stdout + result.stderr)
        result.check_returncode()
        return json.loads((work / "graph.json").read_bytes())

    def graph(self, doc):
        self.check("editor action, rendered scene and one report", doc["editorMenu"] and doc["rendered"] and len(doc["graphs"]) == 1)
        return doc["graphs"][0] if doc["graphs"] else {"initial": None, "states": [], "edges": []}

    def generates(self):
        for shape in ("if", "case", "loop"):
            source = generated(shape)
            for name, path, target, query, fast in (
                ("slow", "top.slow.u", "ERR", "cs", 1), ("fast", "top.fast.u", "RUN", "ns", 1),
                ("copy", "top.copy.u", "RUN", "cs", 1), ("consensus", "", "ERR", "ns", 0),
                ("mixed", "", None, "cs", 1), ("bad_path", "top.missing.u", None, "ns", 1),
            ):
                doc, file = self.run("generate_" + shape + "_" + name, source, "leaf", query, path, hierarchy(fast))
                if not target:
                    self.check("uncertain configuration is explained in report and graph",
                               "instance" in doc["reason"].lower() and doc["reason"] in doc["items"])
                    self.check("no invented edges or active editor action", not doc["graphs"] and not doc["rendered"] and not doc["editorMenu"])
                    continue
                graph = self.graph(doc)
                self.check("one state pair with a definite reset", (graph.get("current"), graph.get("next"), graph["initial"]) == ("cs","ns","IDLE"))
                self.check("only active ordinary RTL states", set(graph["states"]) == {"IDLE",target})
                assignment = "ns = " + target
                line, column = position(source, assignment)
                edges = [e for e in graph["edges"] if e["from"] == "IDLE"]
                self.check("one active go edge and assignment", [(e["to"],e["condition"],e["line"],e["column"]) for e in edges] == [(target,"go",line,column)])
                self.check("label click reaches this instance's physical assignment", any(
                    c["opened"] and c["from"] == "IDLE" and c["to"] == target and Path(c["editorFile"]) == file
                    and (c["editorLine"],c["editorColumn"]) == (line,column) for c in doc.get("clicks",[])))

    def resets(self):
        for name, process, initial in (
            ("later_override", "if (rst) cs <= IDLE;\n    if (force_err) cs <= ERR; else if (!rst) cs <= ns;", ""),
            ("reset_wins", "if (force_err) cs <= ERR;\n    if (rst) cs <= IDLE; else if (!force_err) cs <= ns;", "IDLE"),
            ("same_reset_value", "if (rst) cs <= IDLE; else cs <= ns;\n    if (rst && force_err) cs <= IDLE;", "IDLE"),
            ("conditional_hold", "if (rst) begin if (force_err) cs <= IDLE; end else cs <= ns;", ""),
            ("prior_state_override", "if (rst) cs <= IDLE; else cs <= ns;\n    if (rst) case (cs) RUN: cs <= ERR; endcase", ""),
        ):
            doc, _ = self.run("reset_" + name, reset_source(process))
            graph = self.graph(doc)
            self.check("unique reset agrees with all winning assignments", graph["initial"] == initial)
            self.check("reset badge agrees with report", ("initial" in doc.get("items",[])) == bool(initial))
            normal = [e for e in graph["edges"] if e["from"] == "IDLE" and e["to"] == "RUN"]
            self.check("normal go transition survives", len(normal) == 1 and "go" in normal[0]["condition"])
            if name == "later_override":
                self.check("override wins normal write", any(e["from"] == "IDLE" and e["to"] == "ERR" and e["condition"] == "force_err" for e in graph["edges"])
                           and "!force_err" in normal[0]["condition"])

    def comparisons(self):
        expected = {("IDLE","RUN","go"), ("RUN","IDLE","done")}
        for tag, expression in (
            ("eq","cs == RUN"), ("neq","cs != IDLE"), ("neq_reversed","IDLE != cs"),
            ("case_neq","IDLE !== cs"), ("case_eq","RUN === cs"), ("wild_neq","cs !=? IDLE"),
            ("wild_eq","RUN ==? cs"), ("not","!(cs == IDLE)"), ("not_neq","!(cs != RUN)"),
            ("unbased_one","cs === '1"),
        ):
            source = comparison_source(expression,False)
            doc, file = self.run("compare_" + tag,source)
            graph = self.graph(doc)
            self.check("same two true states and unique reset", set(graph["states"]) == {"IDLE","RUN"} and graph["initial"] == "IDLE")
            self.check("exact two-state behavior", {(e["from"],e["to"],e["condition"]) for e in graph["edges"]} == expected and len(graph["edges"]) == 2)
            for origin, target, guard in expected:
                marker = "if (" + guard + ") "
                line, column = position(source, "cs <= " + target, marker)
                self.check("clicked " + guard, any(c["opened"] and c["from"] == origin and c["to"] == target and
                           Path(c["editorFile"]) == file and (c["editorLine"],c["editorColumn"]) == (line,column) for c in doc.get("clicks",[])))

        states = {"IDLE","RUN","META","HIGH"}
        for tag, expression, true_states in (
            ("logical","cs != META", {"HIGH"}), ("case","cs !== META", {"IDLE","RUN","HIGH"}),
            ("wild","cs !=? META", {"HIGH"}), ("not_unknown","!(cs != META)", set()),
            ("wild_rhs","cs ==? 2'b00", {"IDLE"}), ("wild_reversed","2'b00 ==? cs", {"IDLE","META"}),
            ("wild_all","cs ==? 'z", states), ("logical_x","cs != 'x", set()),
            ("case_x","cs !== 'x", states),
        ):
            source = comparison_source(expression,True)
            doc, _ = self.run("four_" + tag,source)
            graph = self.graph(doc)
            self.check("four distinct declared states", set(graph["states"]) == states)
            true_line, _ = position(source,"cs <= IDLE","if (done)")
            false_line, _ = position(source,"cs <= RUN","if (go)")
            for origin in sorted(states):
                choices = [(e["to"],e["line"]) for e in graph["edges"] if e["from"] == origin and e["line"] in (true_line,false_line)]
                self.check("four-state branch for " + origin, choices == ([("IDLE",true_line)] if origin in true_states else [("RUN",false_line)]))

    def execute(self):
        self.generates()
        self.resets()
        self.comparisons()
        self.name = "main_window"
        work = self.output / self.name
        work.mkdir(parents=True, exist_ok=True)
        (work / "leaf.sv").write_text(generated("if"),encoding="utf-8")
        (work / "top.sv").write_text(hierarchy(1),encoding="utf-8")
        doc = self.invoke(work,[str(self.build / "fsm_graph_review.exe"),"--window",str(work),str(work / "graph")])
        self.results[self.name] = {"report": str(work / "graph.json"), "checks": {}}
        self.check("Qt offscreen", doc["platform"] == "offscreen")
        self.check("editor opens the slow instance", doc.get("boundSlow") and doc.get("sidebarSlow"))
        self.check("reselection moves the editor to fast", doc.get("editorSwitchedToFast"))
        self.check("opening the full view keeps the pinned slow instance", doc.get("savedTarget") == "top.slow.u" and doc.get("expandedStillSlow"))
        (self.output / "results.json").write_text(json.dumps(self.results,indent=2),encoding="utf-8")
        checks = [(case, key, ok) for case, evidence in self.results.items() for key, ok in evidence["checks"].items()]
        for case, key, ok in checks:
            if not ok:
                print(f"FAIL {case}: {key}")
        print(f"{sum(ok for _,_,ok in checks)}/{len(checks)} checks in {len(self.results)} product graph runs")
        return all(ok for _,_,ok in checks)


def position(source, assignment, marker=None):
    line, text = next((i,line) for i,line in enumerate(source.splitlines(),1) if assignment in line and (not marker or marker in line))
    return line, text.index(assignment) + 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--output", type=Path, help="retain reports, RTL and images in this directory")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="zs-fsm-") as scratch:
        passed = Suite(args.build,args.output or Path(scratch)).execute()
    raise SystemExit(0 if passed else 1)
