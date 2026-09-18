#ifndef ROOTED_APP_BOUND_H_
#define ROOTED_APP_BOUND_H_
#include <filesystem>
#include <string>
// Unwraps the Chromium App-Bound (v20) AES key for the browser that owns
// |local_state_path|, using that browser's own elevation service. The key is
// used locally to decrypt the current user's own secrets during import and
// never leaves the machine.
// |local_state_path| must be the "Local State" file inside a "User Data" dir.
bool AppBoundKey(const std::filesystem::path& local_state_path,
                 std::string* key, std::string* error);
// Helper process entry (--rnm-appbound <hex blob>): performs the
// IElevator::DecryptData call and prints "OK <hex key>" to stdout. Runs
// without any CEF or browser initialization.
int AppBoundElevatorClientMain(const std::string& blob_hex);
#endif  // ROOTED_APP_BOUND_H_
