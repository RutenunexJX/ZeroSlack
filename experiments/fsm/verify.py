"""Check the product compiler, semantic report, graph scene and editor source coordinates."""
import argparse
import json
from pathlib import Path

parser = argparse.ArgumentParser()
parser.add_argument("evidence", type=Path)
parser.add_argument("round", type=int)
args = parser.parse_args()
root = args.evidence
checks = 0

def check(condition, message):
    global checks
    if not condition:
        raise AssertionError(message)
    checks += 1

def load(name):
    return json.loads((root / (name + ".json")).read_bytes())

def exact(graph, source, destination, line, expression):
    edges = [e for e in graph["edges"] if (e["from"], e["to"], e["line"]) == (source,destination,line)]
    check(len(edges) == 1, f"{source} to {destination}, line {line}: {edges}")
    check(edges[0]["condition"] == expression, f"expected {expression}, got {edges[0]['condition']}")

sample = load("controller")
g = sample["graphs"][0]
check(g["initial"] == "IDLE", "reset assignment is in the later else arm")
check(g["states"] == ["IDLE", "RUN", "ERR"], "only declared states")
normal = "!(op == 2'b11)"
exact(g,"IDLE","RUN",17,"en && ready && " + normal)
exact(g,"IDLE","ERR",18,"!en && " + normal)
exact(g,"RUN","IDLE",22,"op == 2'd0 && ready && " + normal)
exact(g,"RUN","RUN",23,"!(op == 2'd0) && ready && " + normal)
exact(g,"RUN","ERR",25,"!ready && " + normal)
exact(g,"ERR","IDLE",27,normal)
for state in g["states"]:
    exact(g,state,"ERR",6,"op == 2'b11")
check(len(g["edges"]) == 10, "count explicit writes and register priority")
ordinary = load("ordinary")["graphs"][0]
check(ordinary["initial"] == "IDLE" and len(ordinary["edges"]) == 2, "two-process control")
exact(ordinary,"IDLE","RUN",11,"go")
exact(ordinary,"RUN","IDLE",12,"unconditional")
for module in ["controller","ordinary","repo"]:
    report = load(module)
    check(report["nodes"] > 0 and report["edges"] > 0, module + " rendered")
    check((root / (module + ".png")).is_file(), module + " PNG")
    for edge in report["graphs"][0]["edges"]:
        text = Path(edge["file"]).read_text(encoding="utf-8").splitlines()[edge["line"]-1]
        rhs = text[edge["column"]-1:].lstrip()
        check(rhs.startswith(("cs ", "ns ", "current_state ", "next_state ")), "assignment anchor: " + rhs)
if args.round >= 2:
    current = load("current")
    check(current["graphs"] == sample["graphs"], "both signal names return the same graph")
    check(current["nodes"] == sample["nodes"] and current["edges"] == sample["edges"], "both editor requests render")
    single = load("single")
    graph = single["graphs"][0]
    check(graph["initial"] == "IDLE" and graph["next"] == "", "direct register with no next-state signal")
    check(graph["states"] == ["IDLE","RUN","DONE"], "a runtime expression is not a state")
    exact(graph,"IDLE","RUN",8,"go")
    exact(graph,"RUN","DONE",9,"go")
    exact(graph,"RUN","Unknown target",9,"!go")
    exact(graph,"DONE","IDLE",10,"unconditional")
    partial = load("partial")["graphs"][0]
    uncertain = next(e for e in partial["edges"] if e["line"] == 9)
    check(uncertain["from"] == "WAITING" and uncertain["to"] == "ACTIVE", "partial guard retains the assignment")
    check("Unresolved condition" in uncertain["condition"] and "en" in uncertain["condition"], "partially understood guard is explicit")
    for graph,name in [(graph,"cs"),(partial,"state")]:
        for edge in graph["edges"]:
            line = Path(edge["file"]).read_text(encoding="utf-8").splitlines()[edge["line"]-1]
            check(line[edge["column"]-1:].startswith(name+" "), "exact assignment source")
if args.round >= 3:
    conditional = load("conditional")["graphs"][0]
    exact(conditional,"IDLE","RUN",6,"en || ready")
    exact(conditional,"RUN","IDLE",7,"unconditional")
    no_reset = load("no_reset")
    check(no_reset["graphs"][0]["initial"] == "", "no reset state inferred from a regular assignment")
    check("initial" not in no_reset["items"], "the renderer does not mark a layout starting point as a reset")
    gated = load("gated_reset")
    check(gated["graphs"][0]["initial"] == "" and "initial" not in gated["items"], "a gated reset does not guarantee initial state")
    check(any("state_t'(incoming)" in row for row in load("single")["table"]), "runtime target text is available")
    check("go" in load("single")["items"] and "!go" in load("single")["items"], "short conditions are visible")
    cases = ["ordinary","controller","single","current","repo","partial","conditional","no_reset","gated_reset"]
    if (root/"pdi.json").is_file():
        cases.append("pdi")
        industrial = load("pdi")
        check(len(industrial["graphs"]) == 2, "two elaborated PDI machines")
        graph = next(g for g in industrial["graphs"] if g["current"] == industrial["signal"])
        check(graph["initial"] == "UC_ISSUE_WRITE_ADDRESS" and len(graph["states"]) == 2 and len(graph["edges"]) == 5,
              "PDI write bus machine")
    for name in cases:
        report = load(name)
        check(report["editorMenu"], name + " editor action is enabled and can be requested")
        labels, clicks = report["labels"], report["clicks"]
        check(len(labels) == len(clicks) == report["edges"], name + " one ordinary click per edge")
        for label,click in zip(labels,clicks):
            check(label["delivered"] and label["insideViewport"] and label["shapeContains"], name + " label hit")
            check((click["from"],click["to"],click["line"],click["column"]) ==
                  (label["from"],label["to"],label["line"],label["column"]), name + " exact edge selected")
            check(click["opened"] and (click["line"],click["column"]) ==
                  (click["editorLine"],click["editorColumn"]), name + " editor's actual caret")
            check("Condition="+label["condition"] in label["inspector"], name + " complete condition in the inspector")
print(f"{checks} checks passed")

