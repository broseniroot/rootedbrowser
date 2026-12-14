#pragma once

#include "include/cef_values.h"

namespace rooted::linux_pilot {

// Only native creation of a fixed, bundled document can opt in. Neither a
// renderer-provided URL nor a command-line switch is a bridge capability.
inline CefRefPtr<CefDictionaryValue> OfflineViewInfo() {
  auto info = CefDictionaryValue::Create();
  info->SetBool("rooted.local.document", true);
  return info;
}
inline bool HasOfflineViewInfo(CefRefPtr<CefDictionaryValue> info) {
  return info && info->GetType("rooted.local.document") == VTYPE_BOOL &&
         info->GetBool("rooted.local.document");
}

}  // namespace rooted::linux_pilot
