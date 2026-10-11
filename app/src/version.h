#ifndef ROOTED_VERSION_H_
#define ROOTED_VERSION_H_
// Single source of the product version (docs/INSTALLER-PLAN.md §10).
// rooted.rc (VERSIONINFO), the profile marker, the settings page and
// tools/stage_installer.py all read these macros. Bump only here.
// CI: installer.yml runs on PRs only when this file, installer/** or tools/** change.
// Include guard instead of #pragma once: rc.exe also preprocesses this file.
#define ROOTED_VERSION_MAJOR 8
#define ROOTED_VERSION_MINOR 9
#define ROOTED_VERSION_PATCH 10
#define ROOTED_VERSION_BUILD 13
#define ROOTED_VERSION_STRING "8.9.10.13"
#define ROOTED_VERSION_WSTRING L"8.9.10.13"
#define ROOTED_PRODUCT_NAME "ROOTED Browser"
#define ROOTED_PUBLISHER "ROOTED"
// Same identity the installer registers (AUMID; RegisteredApplications value name
// used by ms-settings:defaultapps?registeredAppUser=).
#define ROOTED_APP_USER_MODEL_ID L"Rooted.Browser"
#define ROOTED_REGISTERED_APP_NAME L"ROOTED"
#define ROOTED_PROFILE_SCHEMA 1
#endif  // ROOTED_VERSION_H_
