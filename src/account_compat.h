#pragma once
// Account-free eShop launch compatibility, merged from the eshop-account-compat plugin.
//
// HOME Menu process (UPID 5):
//   - eShop launch checks that return the "network account required" gate result are
//     changed to 0 (allowed); the eShop meta XML copy is relaxed like in the Menu;
//   - no IOSU or Wii U Menu launch-state reads run in this process; nn::act and
//     ProcUI/VPAD/GX2 probes are logging-only. A pure-memory trace ring records the
//     eShop check/meta/switch events, the hooks try to write
//     wiiu/wiiu-eshop/wiiu-eshop-home.log
//     directly with a raw FS client, and the Wii U Menu logger writes the ring to
//     wiiu/wiiu-eshop/wiiu-eshop.log on its next start or foreground return.
// Menu process:
//   - eShop launch checks that return the "network account required" gate result are
//     changed to 0 (allowed);
//   - the returned in-memory meta XML copy of the eShop gets network_use and
//     online_account_use set from 2 (required) to 1 (optional);
//   - the Menu's nn::act::IsNetworkAccount/IsNetworkAccountEx hooks answer "present"
//     during a short window armed by the eShop launch calls, or when the Menu's
//     AppStart account-check task is handling a pending eShop launch from the
//     launch-check target title (for example a suspended-game launch, where no
//     launch hook runs before the account check). Other titles and Menu account
//     refreshes pass through. IsServerAccountActive*, HasNfsAccount,
//     GetAccountId and GetAccountIdEx are logged only and never changed.
// eShop process:
//   - ACPGetNetworkTime falls back to the console clock only when the real value is
//     missing or invalid.
//
// Nothing on the NAND, in IOSU or in system titles is written. The real account
// services, passwords, tokens, certificates, purchases and entitlements are not
// touched. The nn::act behavior hooks are Menu-only and limited to the eShop launch flow;
// the HOME nn::act hook only records its real result.
// Logging helpers are implemented in main.cpp: the Menu writes to
// wiiu/wiiu-eshop/wiiu-eshop.log, the eShop to OSReport and wiiu/wiiu-eshop/wiiu-eshop-diag.txt.
// The HOME Menu hooks keep a pure-memory trace ring and also try a direct
// write to wiiu/wiiu-eshop/wiiu-eshop-home.log from the overlay.
// Menu trace and account log lines are written only for eShop calls or while an
// eShop launch window is active; other title calls pass through without logging.
// Menu launch state is read by ACPGetLaunchMetaData and by raw ACP launch checks
// during the window so a pending eShop launch can be recognized.

void account_compat_log(const char *fmt, ...);        // Wii U Menu process -> wiiu/wiiu-eshop/wiiu-eshop.log
void account_compat_log_eshop(const char *fmt, ...);  // eShop process -> OSReport + diag text
void account_compat_flush_home_trace();               // Wii U Menu process only: write the HOME Menu trace ring
