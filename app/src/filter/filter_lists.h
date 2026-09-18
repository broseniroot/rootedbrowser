#pragma once
// ROOTED Ф4 — curated built-in filter lists.
//
// These ship inside the binary so a fresh profile blocks the worst offenders
// before any list is downloaded. Users can drop extra EasyList-syntax files
// into %LOCALAPPDATA%\Rooted\filters\ (ads.txt / trackers.txt / custom.txt)
// and they are merged on top of these at startup or via "Обновить списки".
//
// Keep every raw string segment small: MSVC rejects string literals over 16K
// (C2026), which is the same trap the generated help/DOM headers avoid.
#include <string>

namespace rooted::filter {

// Ad networks and ad slots (Category::kAds).
inline std::string DefaultAdList() {
  std::string list = R"ROOTEDFILTER(! ROOTED curated ads (part 1)
||doubleclick.net^$third-party
||googlesyndication.com^$third-party
||googleadservices.com^$third-party
||pagead2.googlesyndication.com^
||adservice.google.com^
||partner.googleadservices.com^
||adnxs.com^$third-party
||adsrvr.org^$third-party
||criteo.com^$third-party
||criteo.net^$third-party
||taboola.com^$third-party
||outbrain.com^$third-party
||pubmatic.com^$third-party
||rubiconproject.com^$third-party
||openx.net^$third-party
||smartadserver.com^$third-party
||casalemedia.com^$third-party
||3lift.com^$third-party
||sharethrough.com^$third-party
||teads.tv^$third-party
||media.net^$third-party
||amazon-adsystem.com^$third-party
)ROOTEDFILTER";
  list += R"ROOTEDFILTER(! ROOTED curated ads (part 2 — RU networks)
||adriver.ru^$third-party
||adfox.ru^$third-party
||ads.adfox.ru^
||banners.adfox.ru^
||an.yandex.ru^
||awaps.yandex.ru^
||yandex.ru/ads/
||yastatic.net/pcode/
||directadvert.ru^$third-party
||marketgid.com^$third-party
||mgid.com^$third-party
||gnezdo.ru^$third-party
||luckyads.pro^$third-party
||buzzoola.com^$third-party
||sape.ru^$third-party
||relap.io^$third-party
||smi2.net^$third-party
||rtb.com.ru^$third-party
||adprofy.net^$third-party
||traffmonetizer.org^$third-party
)ROOTEDFILTER";
  list += R"ROOTEDFILTER(! ROOTED curated ads (part 3 — paths and slots)
/adsbygoogle.js
/pagead/js/adsbygoogle.js
&ad_box_
&adslot=
/ad_frame.
/banner_ad.
##.adsbygoogle
##.ad-banner
##.banner-ad
##.ads-container
##.advertisement
##div[id^="google_ads_iframe"]
##ins.adsbygoogle
)ROOTEDFILTER";
  return list;
}

// Cross-site analytics and behavioural trackers (Category::kTrackers).
inline std::string DefaultTrackerList() {
  return R"ROOTEDFILTER(! ROOTED curated trackers
||google-analytics.com^
||analytics.google.com^$third-party
||googletagmanager.com^$third-party
||stats.g.doubleclick.net^
||connect.facebook.net^$third-party
||facebook.com/tr^
||facebook.com/plugins/like.php^$third-party
||scorecardresearch.com^
||quantserve.com^
||quantcount.com^
||hotjar.com^$third-party
||hotjar.io^$third-party
||mouseflow.com^$third-party
||fullstory.com^$third-party
||smartlook.com^$third-party
||mixpanel.com^$third-party
||api.segment.io^
||cdn.segment.com^
||amplitude.com^$third-party
||api.amplitude.com^
||branch.io^$third-party
||adjust.com^$third-party
||app-measurement.com^
||crazyegg.com^$third-party
||clarity.ms^$third-party
||bat.bing.com^
||analytics.tiktok.com^
||ads-api.twitter.com^
||px.ads.linkedin.com^
||snap.licdn.com^
)ROOTEDFILTER";
}

// RU/CIS telemetry and counters (Category::kTelemetry) — the list the Ф4 plan
// calls out explicitly (Metrika, AppMetrica, Mail.ru, Rambler, TNS).
inline std::string DefaultTelemetryList() {
  return R"ROOTEDFILTER(! ROOTED curated RU telemetry
||mc.yandex.ru/metrika/
||mc.yandex.ru/watch/
||mc.yandex.ru/clmap/
||mc.yandex.ru/pixel/
||mc.yandex.md^
||mc.yandex.com^
||yandex.ru/clck/$third-party
||yandex.ru/pcode-bundles/$third-party
||yastatic.net/s3/metrika/
||appmetrica.yandex.com^
||appmetrica.yandex.net^
||report.appmetrica.yandex.net^
||startup.mobile.yandex.net^
||metrika.yandex.ru^$third-party
||top-fwz1.mail.ru^
||rs.mail.ru^
||ad.mail.ru^
||r.mradx.net^
||dmg.digitaltarget.ru^
||tns-counter.ru^$third-party
||top100.rambler.ru^$third-party
||counter.rambler.ru^$third-party
||rambler.ru/rcm-collector^
||vk.com/rtrg^
||vk.com/js/api/openapi.js$third-party
||ok.ru/dk?st.cmd=logExternal
||sputnik.ru/counter^$third-party
||liveinternet.ru/click^$third-party
||counter.yadro.ru^$third-party
||bs.yandex.ru^
)ROOTEDFILTER";
}

}  // namespace rooted::filter
