#!/usr/bin/env python3
"""
Phase 3 Milestone 3.1: Automated Perceptual Visual QA Oracle.

Compares reference (e.g., SW GS) and candidate (e.g., HW GS) PPM/PNG images
using NVIDIA FLIP (and optional LPIPS when torch+lpips are installed).
Emits a JSON diagnostic bundle with mean/p95/max FLIP, top-5 highest-error
pixel coordinates, and optional RenderDoc (.rdc) metadata when provided.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import tempfile
from pathlib import Path
from typing import Any

import flip_evaluator as flip
import numpy as np
from PIL import Image


def load_rgb_float(path: Path) -> np.ndarray:
    """Load an image (PPM/PNG/etc.) as HxWx3 float32 in [0, 1]."""
    img = Image.open(path).convert("RGB")
    arr = np.asarray(img, dtype=np.float32) / 255.0
    return arr


def try_compute_lpips(ref_arr: np.ndarray, test_arr: np.ndarray) -> float | None:
    """Compute LPIPS if torch and lpips are installed; otherwise return None."""
    try:
        import lpips  # type: ignore
        import torch  # type: ignore
    except ImportError:
        return None

    loss_fn = lpips.LPIPS(net="alex")
    t_ref = torch.from_numpy(ref_arr.transpose(2, 0, 1)).unsqueeze(0) * 2.0 - 1.0
    t_test = torch.from_numpy(test_arr.transpose(2, 0, 1)).unsqueeze(0) * 2.0 - 1.0
    with torch.no_grad():
        val = loss_fn(t_ref, t_test)
    return float(val.item())


def extract_top_pixels(error_map: np.ndarray, top_k: int = 5) -> list[dict[str, Any]]:
    """Return the top-k highest-error (x, y, err) entries from a 2D FLIP error map."""
    flat = error_map.reshape(-1)
    k = min(top_k, flat.size)
    if k == 0:
        return []
    indices = np.argpartition(flat, -k)[-k:]
    indices = indices[np.argsort(-flat[indices])]
    h, w = error_map.shape
    out: list[dict[str, Any]] = []
    for idx in indices:
        y = int(idx // w)
        x = int(idx % w)
        out.append({"x": x, "y": y, "err": float(flat[idx])})
    return out


def inspect_rdc_stub(rdc_path: str | None) -> dict[str, Any] | None:
    """Return basic metadata if an .rdc capture path is supplied."""
    if not rdc_path:
        return None
    p = Path(rdc_path)
    if not p.exists():
        return {"path": str(p), "exists": False}
    return {
        "path": str(p),
        "exists": True,
        "size_bytes": p.stat().st_size,
        "pixel_history_note": "Attach via renderdoc-mcp for full per-event replay",
    }


def evaluate_pair(
    ref_path: Path,
    test_path: Path,
    threshold: float,
    inject_bug: bool = False,
    rdc_path: str | None = None,
) -> dict[str, Any]:
    ref_arr = load_rgb_float(ref_path)
    test_arr = load_rgb_float(test_path)

    if ref_arr.shape != test_arr.shape:
        # Resize test to match ref only for reporting; normally dimensions match.
        test_img = Image.open(test_path).convert("RGB").resize(
            (ref_arr.shape[1], ref_arr.shape[0]), Image.Resampling.BILINEAR
        )
        test_arr = np.asarray(test_img, dtype=np.float32) / 255.0

    if inject_bug:
        test_arr = test_arr.copy()
        h, w, _ = test_arr.shape
        # Perturb a 1/3 x 1/3 region so FLIP mean/max reliably breach threshold.
        test_arr[0 : max(16, h // 3), 0 : max(16, w // 3), 0] = 1.0
        test_arr[0 : max(16, h // 3), 0 : max(16, w // 3), 1] = 0.0
        test_arr[0 : max(16, h // 3), 0 : max(16, w // 3), 2] = 1.0

    error_map, mean_err, _ = flip.evaluate(ref_arr, test_arr, "LDR")
    err_arr = np.asarray(error_map, dtype=np.float32)
    err_2d = err_arr.mean(axis=-1) if err_arr.ndim == 3 else np.squeeze(err_arr)
    p95_err = float(np.percentile(err_2d, 95))
    max_err = float(np.max(err_2d))
    mean_val = float(mean_err)
    lpips_val = try_compute_lpips(ref_arr, test_arr)

    passed = mean_val <= threshold
    bundle: dict[str, Any] = {
        "gate": "flip_qa",
        "ref": str(ref_path),
        "test": str(test_path),
        "width": int(ref_arr.shape[1]),
        "height": int(ref_arr.shape[0]),
        "inject_bug": inject_bug,
        "threshold": threshold,
        "flip": {
            "mean": mean_val,
            "p95": p95_err,
            "max": max_err,
        },
        "lpips": lpips_val,
        "top_pixels": extract_top_pixels(err_2d, 5),
        "rdc": inspect_rdc_stub(rdc_path),
        "passed": passed,
    }
    return bundle


def main() -> int:
    parser = argparse.ArgumentParser(description="Automated FLIP + RenderDoc Visual QA Oracle")
    parser.add_argument("--ref", required=True, help="Reference image path (PPM/PNG)")
    parser.add_argument("--test", required=True, help="Candidate image path (PPM/PNG)")
    parser.add_argument("--threshold", type=float, default=0.05, help="Max allowed FLIP mean")
    parser.add_argument("--rdc", default=None, help="Optional RenderDoc .rdc capture path")
    parser.add_argument("--out", default=None, help="Optional JSON diagnostic output path")
    parser.add_argument(
        "--inject-bug",
        action="store_true",
        help="Perturb a patch in a temp copy of the test image to verify failure detection",
    )
    args = parser.parse_args()

    ref_path = Path(args.ref)
    test_path = Path(args.test)
    if not ref_path.exists():
        print(json.dumps({"gate": "flip_qa", "passed": False, "error": f"Missing ref: {ref_path}"}))
        return 2
    if not test_path.exists():
        print(json.dumps({"gate": "flip_qa", "passed": False, "error": f"Missing test: {test_path}"}))
        return 2

    bundle = evaluate_pair(
        ref_path=ref_path,
        test_path=test_path,
        threshold=args.threshold,
        inject_bug=args.inject_bug,
        rdc_path=args.rdc,
    )

    payload = json.dumps(bundle, indent=2)
    if args.out:
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(payload + "\n", encoding="utf-8")

    print(payload)
    return 0 if bundle["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
