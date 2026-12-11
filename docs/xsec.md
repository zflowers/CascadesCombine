# Cross-Section Registry & `XsecTool` Architecture

> **Status on this branch (`fix/xsectool-audit`):** [`src/XsecTool.cc`](../src/XsecTool.cc) carries the **standalone drop-in C++ fixes** (preserving [`include/XsecTool.hh`](../include/XsecTool.hh) and legacy model compatibility with zero extra dependencies), and [`macro/PlotLimitJSON.C`](../macro/PlotLimitJSON.C) adds the `2.77x` 4-fold `TSlepSlep` scaling plus the missing `kHN2C1` branch in `Plot2DHist_MCvMP`. The pure-Python registry (`ku_susy.xsec`) and the pure-Python [`CollectLimits.py`](../macro/CollectLimits.py) replacement live in [`KU_SUSY_framework`](https://gitlab.cern.ch/dgrove/KU_SUSY_framework/-/blob/main/docs/xsec.md).

---

## 1. Architecture Overview

```text
  Raw Inputs (authoritative, audited)
   ├── src/ku_susy/xsec/data/bkg_overrides.toml   (106 cited BR / k-factor / NNLO overrides)
   ├── src/ku_susy/xsec/data/signals_1d.json      (12 tables: 13.0 & 13.6 TeV)
   ├── src/ku_susy/xsec/data/higgsino_2d.csv      (3,028 2D (MN1, MN2) NNLO+NNLL points)
   └── CMS XSDB JSON snapshot (e.g. info_XSDB_*.json at submit/build time)
                    │
                    ▼
   Pure-Python Core (KU_SUSY_framework: stdlib-only Python 3.9+ via _toml.py)
   ├── resolver.py   -> XsecResolver, route_signal, log_log_interp, resolve_xsdb_conflict
   ├── linter.py     -> lint_datasets (catches 26 double-counted + 8 missing-era gaps)
   ├── export.py     -> validates overrides/tables/points -> resolved_xsec_catalog.json
   └── reweight.py   -> build_v11_bkg_reweight_map, compute_{bkg,signal}_reweight_factor
                    │
        ┌───────────┴───────────────┬──────────────────────────────┐
        ▼                           ▼                              ▼
  KU_SUSY_framework          SUSYCascades (contrib/)       CascadesCombine (contrib/)
  limits/xsec.py             XsecTool.cc (127 lines)       CollectLimits.py + PlotLimitJSON.C
  calls load_signals_1d,     reads resolved_xsec_catalog   Python stamps "xsec_fb" in JSON;
  load_higgsino_2d,          .json only (0 hardcoded       PlotLimitJSON reads entry["xsec_fb"]
  route_signal directly      tables or N_SMS counts)       with XsecTool removed
```

The single source of truth in `KU_SUSY_framework` (`src/ku_susy/xsec/`) uses **only the Python standard library** and parses cleanly under Python 3.9+ AST rules so the exact same code can run locally and inside CMSSW on LPC without third-party dependencies.

---

## 2. Immediate Drop-In Fixes in `CascadesCombine` ([`src/XsecTool.cc`](../src/XsecTool.cc) & [`macro/PlotLimitJSON.C`](../macro/PlotLimitJSON.C))

Until Combine limit plotting switches to reading Python-stamped `"xsec_fb"` directly from JSON, this branch updates the standalone C++ path cleanly:
- **ASan container-overflow fix (`src/XsecTool.cc`):** Fixes out-of-bounds vector indexing in `InitMap_Mass_SMS()` / `GetXsec_SMS()` (e.g. Run 3 `TChiWZ`).
- **Run 3 (`13.6` TeV) tables & piecewise log-log interpolation:** Uses `13.6` TeV LHC SUSY Xsec WG NNLOapprox+NNLL cross sections for `TSlepSlep`, `TChiWZ`, `TChiWW`, and `Higgsino`, with piecewise linear interpolation in $(\ln m, \ln \sigma)$.
- **106 cited background overrides & XSDB tie-breaking:** Syncs all background branching-fraction, factor-of-2, NNLO+NNLL top, and Run 2 HT $k$-factor fixes along with `ResolveXsecConflict()` era matching.
- **`PlotLimitJSON.C` fixes:** Applies the `2.77x` 4-fold `L+R` slepton factor for `kTSlSl` and adds the missing `kHN2C1` branch inside `Plot2DHist_MCvMP()` to match `Plot2DHist_dMvMP()`.

---

## 3. Central Registry Design in `KU_SUSY_framework`

### 3.1 Declarative Reference Data (`src/ku_susy/xsec/data/`)
- **`bkg_overrides.toml`:** 106 declarative background cross-section overrides in `pb`, each carrying `category`, `energy_tev`, `citation`, and optional algebraic `formula`, `base_pb`, and `factor` (checked via AST arithmetic in `eval_formula()`).
- **`signals_1d.json`:** Strictly scoped to the 4 active analysis models (`TSlepSlep`, `TChiWZ`, `TChiWW`, and degenerate `Higgsino` `C1N2`/`N1N2`) at `13.0` TeV and `13.6` TeV.
- **`higgsino_2d.csv`:** 3,028 non-degenerate 2D `(MN1, MN2)` NNLO+NNLL points across `C1N2_higgsino` and `N1N2_higgsino` at `13.0` and `13.6` TeV.
- **`resolved_xsec_catalog.json`:** Deterministic `schema_version = 1` flat JSON snapshot (`136.9 KB`, in `fb`) bundling all 898 active `(filetag, dataset)` background tuples across all 10 eras, all 12 1D signal tables, all 4 2D Higgsino grids, and a canonical `catalog_sha256`.

### 3.2 Stdlib-Only Resolver, Exporter, Linter & Reweighter
- **`resolver.py` & `_toml.py`:** `XsecResolver` resolves backgrounds with precedence `bkg_overrides.toml -> era-matched XSDB JSON -> resolved_xsec_catalog.json` (fail-fast `XsecLookupError` on missing entries). `route_signal()` handles dataset/model routing, branching ratios (`0.10099` for `ZToLL`), and optional `2.77x` `TSlepSlep` multiplicity scaling (`apply_scale=True`).
- **2D Higgsino fallback guard:** `HiggsinoGrid2D` quantizes `(MN1, MN2)` to centi-GeV (`100`) and applies the `526/576 -> 525/575 GeV` fallback **only** when `MN1_q > 0` so collapsed `MN1 = 0` points fail fast.
- **`export.py`, `linter.py` & `reweight.py`:** `python3 -m ku_susy.xsec build` validates tables/overrides, detects dataset catalog overlaps/gaps (`lint_datasets()`), and exports `resolved_xsec_catalog.json`; `reweight.py` computes `new_xsec_fb / old_xsec_fb` scale factors for v11 skims.

### 3.3 Long-Term Pure-Python `CascadesCombine` Target (`contrib/cascadescombine/` in `KU_SUSY_framework`)
Once `ku_susy.xsec` is available in the Combine environment:
- `contrib/cascadescombine/CascadesCombine_python_xsec.patch` **deletes `include/XsecTool.hh` and `src/XsecTool.cc` completely**.
- `macro/CollectLimits.py` stamps `"xsec_fb"` directly from `ku_susy.xsec.get_signal_xsec_fb(..., apply_scale=True)` (including `2.77x` for `TSlepSlep` and true 2D `(MP, MN1)` NNLO+NNLL cross sections for `Higgsino`), supporting both PyROOT and `uproot`.
- `macro/PlotLimitJSON.C` removes `#include "../src/XsecTool.cc"` and `g_Xsec`, reading `entry["xsec_fb"]` directly via `nlohmann::json`.

---

## 4. Verification
- **Drop-in `src/XsecTool.cc`:** Compiled cleanly against [`include/XsecTool.hh`](../include/XsecTool.hh) with `clang++ -std=c++17 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined` (`0` warnings, `0` errors).
- **Central registry & Combine mock integration:** Full `KU_SUSY_framework` `pytest` suite (`tests/test_xsec_registry.py`, `tests/test_xsec_integrations.py`) verifies `<1e-12` Python <-> C++ parity, `<0.1%` WG JSON closure, `<0.5%` 25 GeV log-log interpolation, and `CollectLimits.py` + `nlohmann::json` entry parsing across all 4 active signal models at `13.0` and `13.6` TeV.
