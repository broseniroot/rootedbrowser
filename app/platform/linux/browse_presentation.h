// UI-thread policy for the real CEF Views used by BrowseWindow.
#ifndef ROOTED_LINUX_BROWSE_PRESENTATION_H_
#define ROOTED_LINUX_BROWSE_PRESENTATION_H_

namespace rooted::linux_pilot {

// A browser being attached and live is not proof of a compositor frame. Do
// not wait for load completion: a loading tab can already have useful pixels.
// Never keep an old document on screen under the new tab's selection if the
// requested slot cannot yet be shown.
template <class Views, class Slot, class IsContent>
bool PresentBrowseSlot(const Views& views, Slot selected, bool ready, IsContent content) {
  const auto incoming = views.find(selected);
  const bool show = ready && incoming != views.end() && content(selected) &&
                    incoming->second && incoming->second->IsValid() &&
                    incoming->second->IsAttached();
  // Reveal the incoming view before hiding siblings, irrespective of how
  // signed slots (network views and trusted internal pages) sort in the map.
  if (show && !incoming->second->IsVisible()) incoming->second->SetVisible(true);
  for (const auto& [slot, view] : views) {
    if (!content(slot) || (show && slot == selected) || !view || !view->IsValid())
      continue;
    if (view->IsVisible()) view->SetVisible(false);
  }
  return show;
}

}  // namespace rooted::linux_pilot

#endif  // ROOTED_LINUX_BROWSE_PRESENTATION_H_
