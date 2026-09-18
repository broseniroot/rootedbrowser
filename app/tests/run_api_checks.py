#!/usr/bin/env python3
"""Run only offline API checks, never build or launch the browser."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--node",default=shutil.which("node"))
    parser.add_argument("--report",type=Path)
    args=parser.parse_args()
    if not args.node: parser.error("Node.js is required; pass --node with its path")
    commands=[
        [sys.executable,str(ROOT/"ui-source/api_contract.py"),"--check"],
        [sys.executable,str(ROOT/"tests/regression_api_contract.py")],
        [args.node,str(ROOT/"tests/regression_api_contract.mjs")],
        [args.node,str(ROOT/"tests/regression_jscript_runtime.mjs")],
        [sys.executable,str(ROOT/"tests/phase6_v2_real_static.py")],
    ]
    syntax_files=["ui-source/ai-core.js","ui-source/ai.js","ui-source/module-design.js",
                  "ui-source/design-api.js","ui-source/api-contract.generated.js",
                  "examples/modules/newtab-night/main.js"]
    commands.extend([args.node,"--check",str(ROOT/file)] for file in syntax_files)
    results=[]
    for command in commands:
        result=subprocess.run(command,cwd=ROOT,capture_output=True,text=True,encoding="utf-8",errors="replace")
        item={"command":command,"exitCode":result.returncode,"stdout":result.stdout,"stderr":result.stderr}
        results.append(item)
        print(("PASS" if result.returncode==0 else "FAIL")+": "+" ".join(command[1:]))
        if result.returncode: print(result.stdout+result.stderr)
    report={"nativeBuildPerformed":False,"liveBrowserTestPerformed":False,"providerChatTestPerformed":False,
            "apiRevision":json.loads((ROOT/"api/api-generation.lock.json").read_text(encoding="utf-8"))["apiRevision"],
            "passedCommands":sum(r["exitCode"]==0 for r in results),"totalCommands":len(results),"results":results}
    if args.report:
        args.report.write_text(json.dumps(report,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
    return 0 if all(r["exitCode"]==0 for r in results) else 1
if __name__=="__main__":sys.exit(main())
