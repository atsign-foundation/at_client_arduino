#!/usr/bin/env python3
"""Convert `pio check --json-output` results to SARIF v2.1.0."""

import json
import os
import sys
from pathlib import Path

SEVERITY_MAP = {
    "high": "error",
    "medium": "warning",
    "low": "note",
}


def convert(pio_json_path: str, sarif_out_path: str, repo_root: str) -> None:
    raw = Path(pio_json_path).read_text(encoding="utf-8")
    # pio check may print non-JSON status lines before the JSON payload
    json_start = raw.find("[")
    data = json.loads(raw[json_start:]) if json_start != -1 else []

    rules: dict[str, dict] = {}
    results: list[dict] = []
    root_path = Path(repo_root).resolve()

    for env_entry in data:
        tool_name = env_entry.get("tool", "pio-check")
        for defect in env_entry.get("defects", []):
            defect_id = defect.get("id") or f"{tool_name}-defect"
            rule_id = f"{tool_name}/{defect_id}"
            message = defect.get("message", "Static analysis defect")
            severity = defect.get("severity", "medium").lower()
            level = SEVERITY_MAP.get(severity, "warning")

            if rule_id not in rules:
                rules[rule_id] = {
                    "id": rule_id,
                    "shortDescription": {"text": defect_id},
                    "defaultConfiguration": {"level": level},
                }

            file_path = Path(defect.get("file", ""))
            try:
                rel_uri = file_path.resolve().relative_to(root_path).as_posix()
            except ValueError:
                rel_uri = file_path.as_posix()

            line = max(int(defect.get("line", 1)), 1)
            column = max(int(defect.get("column", 1)), 1)

            results.append(
                {
                    "ruleId": rule_id,
                    "level": level,
                    "message": {"text": message},
                    "locations": [
                        {
                            "physicalLocation": {
                                "artifactLocation": {"uri": rel_uri},
                                "region": {
                                    "startLine": line,
                                    "startColumn": column,
                                },
                            }
                        }
                    ],
                }
            )

    sarif = {
        "$schema": "https://json.schemastore.org/sarif-2.1.0.json",
        "version": "2.1.0",
        "runs": [
            {
                "tool": {
                    "driver": {
                        "name": "PlatformIO Check (Clang-Tidy & Cppcheck)",
                        "rules": list(rules.values()),
                    }
                },
                "results": results,
            }
        ],
    }

    Path(sarif_out_path).write_text(
        json.dumps(sarif, indent=2), encoding="utf-8"
    )


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: pio_to_sarif.py <pio-results.json> <results.sarif>")
    convert(sys.argv[1], sys.argv[2], os.getcwd())