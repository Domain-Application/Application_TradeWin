---
name: tradewin
description: >-
  Project facts for Application_Einv\Application_TradeWin (Application_TradeWin; C++ MFC, ships
  as VC6): build and release, the database it points at, and what is specific to this repo. Use
  for any build, release, test, crash or data question in this repo, before the general skills.
  Add new knowledge that is true only for this repo here (see the skill-maintenance skill).
---

# Application_TradeWin - project facts

General how-to lives in the shared skills; this file holds only what is true for this repo.
Index of all repos and their project skills: the `domain-repos` skill.

## Repo

- Path (KELVIN): `E:\Dev Container\Git Repo\Application_Einv\Application_TradeWin`
- Remote: https://github.com/Domain-Application/Application_TradeWin.git; branch at survey: `main`
- Last commit at survey: 2026-02-09 E-Invoice enhancement
- Stack: C++ MFC, ships as VC6

## Build and release

- Project files: `.dsp` (VC6).
- **Ships as VC6**: the newest exe `wb20260814.exe (2026-08-14)` loads `MFC42.DLL` (checked 2026-11-12). Build with VC6 - `vc6-build-debug` skill.
- Exes in the repo root (newest first): wb20260814.exe, tradewin_scale_20260209.exe, tradewin_test.exe

## Database

- PROVIDER.SYS: tradewin_dev on kelvin (SQL login) - as found in the repo. **Check whether this is a test or a customer/production server before running anything that writes.**

## Known incidents and decisions

- (none recorded yet - add dated, proven entries here)

<!-- Facts above were read from the repo on 2026-11-12 by a survey script (project files, PROVIDER.SYS/appsettings without credentials, root files). -->
