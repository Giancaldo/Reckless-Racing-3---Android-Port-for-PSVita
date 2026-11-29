/*
 * java.c -- Fake Java side for Reckless Racing 3 (Pixelbite, Polarbit "Fuse" engine).
 *
 * The game's native library (libRRZ.so) calls back into Java through three
 * tables:
 *   - JNIManager "JniTable" (Fuse engine, same as Reckless Racing 2):
 *       FuseEgl, FuseSystem, FuseAudio, FuseSensor, Drm, InputDialog,
 *       Facebook, ads, billing, Media, FuseWebView, telemetry.
 *   - java::CRR3JNI (game specific, methods of com.polarbit.fuse.Fuse):
 *       Flurry*, IAP, Telemetry_Event, GetPackageVersion, Kamcord, getObbPath.
 *   - bite::java::CBiteGlue (methods of com.polarbit.fuse.Fuse):
 *       activity indicator, IsContextValid, runOnUIThread, device language/name.
 * Everything that is not needed on the Vita (ads, billing, Facebook, web view,
 * telemetry, analytics) is a harmless stub.
 *
 * Still TODO:
 *   - Media.*             : Android MediaPlayer (music) - not implemented yet.
 */

#include <falso_jni/FalsoJNI.h>
#include <falso_jni/FalsoJNI_Impl.h>
#include <falso_jni/FalsoJNI_Logger.h>

#include <psp2/apputil.h>
#include <psp2/system_param.h>

#include "utils/logger.h"
#include "rr3.h"

#include <string.h>

/* Constructor method names are "<class path>/<init>" in FalsoJNI. */
#define CLS "com/polarbit/fuse/"

/* ---------- FuseEgl ---------- */
static jboolean EglCreate(jmethodID id, va_list args) {
    l_info("[java] FuseEgl.EglCreate");
    return JNI_TRUE;
}
static jboolean EglUpdateDisplay(jmethodID id, va_list args) {
    // Called by the game at the end of every frame (Java: eglSwapBuffers).
    rr3_swap();
    return JNI_TRUE;
}
static jboolean EglActivate(jmethodID id, va_list args) {
    jboolean on = va_arg(args, int);
    l_info("[java] FuseEgl.Activate(%d)", (int)on);
    return JNI_TRUE;
}

/* ---------- FuseSystem ---------- */
static jobject GetIMEI(jmethodID id, va_list args)            { return jni->NewStringUTF(&jni, "000000000000000"); }
static jobject GetPhoneNr(jmethodID id, va_list args)         { return jni->NewStringUTF(&jni, ""); }
static jobject GetCountryCode(jmethodID id, va_list args)     { return jni->NewStringUTF(&jni, "IT"); }
static jobject GetOperatorName(jmethodID id, va_list args)    { return jni->NewStringUTF(&jni, ""); }
static jobject GetModelName(jmethodID id, va_list args)       { return jni->NewStringUTF(&jni, "PSVita"); }
static jobject GetPlatformVersion(jmethodID id, va_list args) { return jni->NewStringUTF(&jni, "5.1.1"); }
static jint GetScreenInches(jmethodID id, va_list args)       { return 5; }
static jint GetDeviceTypeHint(jmethodID id, va_list args)     { return 0; }
static void LaunchUrl(jmethodID id, va_list args) {
    l_info("[java] FuseSystem.LaunchUrl (ignored)");
}

/* ---------- FuseAudio ---------- */
static void AudioStop(jmethodID id, va_list args) {
    l_info("[java] FuseAudio.AudioStop");
    rr3_audio_stop();
}
static jint AudioStart(jmethodID id, va_list args) {
    l_info("[java] FuseAudio.AudioStart");
    rr3_audio_start();
    return 0;
}
static jint AudioCreate(jmethodID id, va_list args) {
    jint a = va_arg(args, int);
    jint b = va_arg(args, int);
    jint c = va_arg(args, int);
    jint d = va_arg(args, int);
    l_info("[java] FuseAudio.AudioCreate(%d, %d, %d, %d)", a, b, c, d);
    rr3_audio_create(a, b, c, d); // rate, channels, bits, buffer size
    return 0;                     // 0 = success in the original Java code
}
static jint AudioGetVolume(jmethodID id, va_list args) { return 100; }
static void AudioSetVolume(jmethodID id, va_list args) {
    jint l = va_arg(args, int);
    jint r = va_arg(args, int);
    l_info("[java] FuseAudio.AudioSetVolume(%d, %d)", l, r);
}

/* ---------- FuseSensor ---------- */
static jboolean ActivateAccelerometer(jmethodID id, va_list args) { return JNI_FALSE; }

/* ---------- Constructors (all just return a dummy object) ---------- */
static jobject NewDummyObject(jmethodID id, va_list args) {
    return (jobject)0x42424242;
}

/* ---------- Drm ---------- */
static jint DoLicenseCheck(jmethodID id, va_list args) {
    // Java starts an asynchronous check (returns 1) and later the callback
    // sends Jni.OnEvent(Event_Drm = 6, 44, 0, 0, 0). We queue that event so it
    // is delivered before the next frame, like Java would.
    l_info("[java] Drm.doLicenseCheck -> queue 'licensed' event");
    rr3_queue_event(6, 44, 0, 0, 0);
    return 1;
}

/* ---------- InputDialog ---------- */
static jint InputDialogShow(jmethodID id, va_list args)      { return 0; }
static jint InputDialogGetStatus(jmethodID id, va_list args) { return 0; }
static jobject InputDialogGetMessage(jmethodID id, va_list args) {
    return jni->NewStringUTF(&jni, "");
}

/* ---------- Facebook (all no-ops) ---------- */
static void FbNoop(jmethodID id, va_list args) { }

/* ---------- Ads (all no-ops) ---------- */
static jint AdGetSize(jmethodID id, va_list args) { return 0; }
static void AdNoop(jmethodID id, va_list args) { }

/* ---------- Billing (no-ops) ---------- */
static void BillingNoop(jmethodID id, va_list args) { }

/* ---------- Media (music): TODO ---------- */
static jint MediaPlay(jmethodID id, va_list args) {
    l_info("[java] Media.play (music not implemented yet)");
    return 0;
}
static jint MediaStop(jmethodID id, va_list args)   { return 0; }
static jint MediaPause(jmethodID id, va_list args)  { return 0; }
static jint MediaResume(jmethodID id, va_list args) { return 0; }

/* ---------- WebView / telemetry (no-ops) ---------- */
static jint WebViewOpen(jmethodID id, va_list args)  { return 0; }
static void WebViewClose(jmethodID id, va_list args) { }
static void TelemetrySubmit(jmethodID id, va_list args) { }

/* ---------- com.polarbit.fuse.Fuse: RR3 specific (java::CRR3JNI) ---------- */
static void FuseNoop(jmethodID id, va_list args) { }
static jboolean FuseFalse(jmethodID id, va_list args) { return JNI_FALSE; }
static jboolean FuseTrue(jmethodID id, va_list args)  { return JNI_TRUE; }
static jobject GetPackageVersion(jmethodID id, va_list args) {
    return jni->NewStringUTF(&jni, "1.2.1"); // versionName in AndroidManifest.xml
}
static jobject GetObbPath(jmethodID id, va_list args) {
    // Java returns "/sdcard/Android/obb/". The game then opens
    //   <path>com.pixelbite.rr3/main.101.com.pixelbite.rr3.obb
    //   <path>com.pixelbite.rr3/patch.106.com.pixelbite.rr3.obb
    // The path MUST start with '/': PFile::Open() only uses a path as it is
    // when it is absolute (Android style); anything else gets the save
    // folder prepended. io.c redirects /sdcard/Android/obb/ to DATA_PATH.
    l_info("[java] Fuse.getObbPath -> /sdcard/Android/obb/ (= " DATA_PATH ")");
    return jni->NewStringUTF(&jni, "/sdcard/Android/obb/");
}

/* ---------- com.polarbit.fuse.Fuse: BITE glue (bite::java::CBiteGlue) ---------- */
static void ShowActivityIndicator(jmethodID id, va_list args) {
    l_info("[java] Fuse.ShowActivityIndicator");
}
static void HideActivityIndicator(jmethodID id, va_list args) {
    l_info("[java] Fuse.HideActivityIndicator");
}
static void RunOnUIThread(jmethodID id, va_list args) {
    jlong ptr = va_arg(args, jlong);
    rr3_run_on_ui_thread(ptr);
}

/* Java uses Locale.getISO3Language() / getISO3Country(). */
static int vita_language(void) {
    int lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &lang);
    return lang;
}
static jobject GetDeviceLanguage(jmethodID id, va_list args) {
    const char *iso3;
    switch (vita_language()) {
        case SCE_SYSTEM_PARAM_LANG_JAPANESE:      iso3 = "jpn"; break;
        case SCE_SYSTEM_PARAM_LANG_FRENCH:        iso3 = "fra"; break;
        case SCE_SYSTEM_PARAM_LANG_SPANISH:       iso3 = "spa"; break;
        case SCE_SYSTEM_PARAM_LANG_GERMAN:        iso3 = "deu"; break;
        case SCE_SYSTEM_PARAM_LANG_ITALIAN:       iso3 = "ita"; break;
        case SCE_SYSTEM_PARAM_LANG_DUTCH:         iso3 = "nld"; break;
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT:
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR: iso3 = "por"; break;
        case SCE_SYSTEM_PARAM_LANG_RUSSIAN:       iso3 = "rus"; break;
        case SCE_SYSTEM_PARAM_LANG_KOREAN:        iso3 = "kor"; break;
        case SCE_SYSTEM_PARAM_LANG_CHINESE_T:
        case SCE_SYSTEM_PARAM_LANG_CHINESE_S:     iso3 = "zho"; break;
        case SCE_SYSTEM_PARAM_LANG_FINNISH:       iso3 = "fin"; break;
        case SCE_SYSTEM_PARAM_LANG_SWEDISH:       iso3 = "swe"; break;
        case SCE_SYSTEM_PARAM_LANG_DANISH:        iso3 = "dan"; break;
        case SCE_SYSTEM_PARAM_LANG_NORWEGIAN:     iso3 = "nor"; break;
        case SCE_SYSTEM_PARAM_LANG_POLISH:        iso3 = "pol"; break;
        case SCE_SYSTEM_PARAM_LANG_TURKISH:       iso3 = "tur"; break;
        default:                                  iso3 = "eng"; break;
    }
    l_info("[java] Fuse.getDeviceLanguage -> %s", iso3);
    return jni->NewStringUTF(&jni, iso3);
}
static jobject GetDeviceLanguageCountry(jmethodID id, va_list args) {
    const char *iso3;
    switch (vita_language()) {
        case SCE_SYSTEM_PARAM_LANG_JAPANESE:      iso3 = "JPN"; break;
        case SCE_SYSTEM_PARAM_LANG_FRENCH:        iso3 = "FRA"; break;
        case SCE_SYSTEM_PARAM_LANG_SPANISH:       iso3 = "ESP"; break;
        case SCE_SYSTEM_PARAM_LANG_GERMAN:        iso3 = "DEU"; break;
        case SCE_SYSTEM_PARAM_LANG_ITALIAN:       iso3 = "ITA"; break;
        case SCE_SYSTEM_PARAM_LANG_DUTCH:         iso3 = "NLD"; break;
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT: iso3 = "PRT"; break;
        case SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR: iso3 = "BRA"; break;
        case SCE_SYSTEM_PARAM_LANG_RUSSIAN:       iso3 = "RUS"; break;
        case SCE_SYSTEM_PARAM_LANG_KOREAN:        iso3 = "KOR"; break;
        case SCE_SYSTEM_PARAM_LANG_CHINESE_T:     iso3 = "TWN"; break;
        case SCE_SYSTEM_PARAM_LANG_CHINESE_S:     iso3 = "CHN"; break;
        case SCE_SYSTEM_PARAM_LANG_FINNISH:       iso3 = "FIN"; break;
        case SCE_SYSTEM_PARAM_LANG_SWEDISH:       iso3 = "SWE"; break;
        case SCE_SYSTEM_PARAM_LANG_DANISH:        iso3 = "DNK"; break;
        case SCE_SYSTEM_PARAM_LANG_NORWEGIAN:     iso3 = "NOR"; break;
        case SCE_SYSTEM_PARAM_LANG_POLISH:        iso3 = "POL"; break;
        case SCE_SYSTEM_PARAM_LANG_TURKISH:       iso3 = "TUR"; break;
        case SCE_SYSTEM_PARAM_LANG_ENGLISH_GB:    iso3 = "GBR"; break;
        default:                                  iso3 = "USA"; break;
    }
    return jni->NewStringUTF(&jni, iso3);
}
static jobject GetDeviceName(jmethodID id, va_list args) {
    return jni->NewStringUTF(&jni, "psvita");
}

/*
 * JNI Methods
 *
 * FalsoJNI looks methods up by name only (the class is ignored), so a name
 * shared by several Java classes must have the same return type everywhere:
 *   IsContextValid  (Fuse, MainTask, FuseEgl)  -> boolean
 */

NameToMethodID nameToMethodId[] = {
    { 100, "EglCreate",              METHOD_TYPE_BOOLEAN },
    { 101, "EglUpdateDisplay",       METHOD_TYPE_BOOLEAN },
    { 102, "Activate",               METHOD_TYPE_BOOLEAN },
    { 103, "GetIMEI",                METHOD_TYPE_OBJECT },
    { 104, "GetPhoneNr",             METHOD_TYPE_OBJECT },
    { 105, "GetCountryCode",         METHOD_TYPE_OBJECT },
    { 106, "GetOperatorName",        METHOD_TYPE_OBJECT },
    { 107, "GetModelName",           METHOD_TYPE_OBJECT },
    { 108, "GetPlatformVersion",     METHOD_TYPE_OBJECT },
    { 109, "LaunchUrl",              METHOD_TYPE_VOID },
    { 110, "AudioStop",              METHOD_TYPE_VOID },
    { 111, "AudioStart",             METHOD_TYPE_INT },
    { 112, "AudioCreate",            METHOD_TYPE_INT },
    { 113, "AudioGetVolume",         METHOD_TYPE_INT },
    { 114, "AudioSetVolume",         METHOD_TYPE_VOID },
    { 115, "ActivateAccelerometer",  METHOD_TYPE_BOOLEAN },
    { 116, CLS "license/Drm/<init>", METHOD_TYPE_OBJECT },
    { 117, "doLicenseCheck",         METHOD_TYPE_INT },
    { 118, CLS "input/InputDialog/<init>", METHOD_TYPE_OBJECT },
    { 119, "Show",                   METHOD_TYPE_INT },
    { 120, "GetStatus",              METHOD_TYPE_INT },
    { 121, "GetMessage",             METHOD_TYPE_OBJECT },
    { 122, CLS "facebook/FuseFaceBook/<init>", METHOD_TYPE_OBJECT },
    { 123, "Login",                  METHOD_TYPE_VOID },
    { 124, "Logout",                 METHOD_TYPE_VOID },
    { 125, "PostOnWall",             METHOD_TYPE_VOID },
    { 126, "Like",                   METHOD_TYPE_VOID },
    { 127, "GetFriends",             METHOD_TYPE_VOID },
    { 128, CLS "ads/AdViewMain/<init>", METHOD_TYPE_OBJECT },
    { 129, "getWidth",               METHOD_TYPE_INT },
    { 130, "getHeight",              METHOD_TYPE_INT },
    { 131, "createAdView",           METHOD_TYPE_VOID },
    { 132, "showAdView",             METHOD_TYPE_VOID },
    { 133, "hideAdView",             METHOD_TYPE_VOID },
    { 134, "refreshAdView",          METHOD_TYPE_VOID },
    { 135, "switchStream",           METHOD_TYPE_VOID },
    { 136, "postDisableAdsMessage",  METHOD_TYPE_VOID },
    { 137, CLS "ads/InterstitialManager/<init>", METHOD_TYPE_OBJECT },
    { 138, "initInterstitialManager", METHOD_TYPE_VOID },
    { 139, "showInterstitial",       METHOD_TYPE_VOID },
    { 140, CLS "billing/InAppBilling/<init>", METHOD_TYPE_OBJECT },
    { 141, "initiatePurchase",       METHOD_TYPE_VOID },
    { 142, "stopPurchase",           METHOD_TYPE_VOID },
    { 143, "refreshPurchases",       METHOD_TYPE_VOID },
    { 144, "infoPurchase",           METHOD_TYPE_VOID },
    { 145, CLS "media/Media/<init>", METHOD_TYPE_OBJECT },
    { 146, "play",                   METHOD_TYPE_INT },
    { 147, "stop",                   METHOD_TYPE_INT },
    { 148, "pause",                  METHOD_TYPE_INT },
    { 149, "resume",                 METHOD_TYPE_INT },
    { 150, CLS "FuseWebView/<init>", METHOD_TYPE_OBJECT },
    { 151, "open",                   METHOD_TYPE_INT },
    { 152, "close",                  METHOD_TYPE_VOID },
    { 153, "TelemetrySubmit",        METHOD_TYPE_VOID },
    // New in RR3: FuseSystem
    { 154, "GetScreenInches",        METHOD_TYPE_INT },
    { 155, "GetDeviceTypeHint",      METHOD_TYPE_INT },
    // New in RR3: Facebook through com.polarbit.fuse.FuseFaceBook
    { 156, CLS "FuseFaceBook/<init>", METHOD_TYPE_OBJECT },
    { 157, "Initialize",             METHOD_TYPE_VOID },
    // New in RR3: com.polarbit.fuse.Fuse (java::CRR3JNI)
    { 160, "FlurryBegin",            METHOD_TYPE_VOID },
    { 161, "FlurryPushKeyValue",     METHOD_TYPE_VOID },
    { 162, "FlurryEnd",              METHOD_TYPE_VOID },
    { 163, "CheckPurchases",         METHOD_TYPE_BOOLEAN },
    { 164, "PurchaseIAP",            METHOD_TYPE_BOOLEAN },
    { 165, "IsIapSupported",         METHOD_TYPE_BOOLEAN },
    { 166, "AreSkusRead",            METHOD_TYPE_BOOLEAN },
    { 167, "Telemetry_Event",        METHOD_TYPE_VOID },
    { 168, "GetPackageVersion",      METHOD_TYPE_OBJECT },
    { 169, "KC_ShowWatchInterface",  METHOD_TYPE_VOID },
    { 170, "KC_Available",           METHOD_TYPE_BOOLEAN },
    { 171, "getObbPath",             METHOD_TYPE_OBJECT },
    // New in RR3: com.polarbit.fuse.Fuse (bite::java::CBiteGlue)
    { 180, "ShowActivityIndicator",  METHOD_TYPE_VOID },
    { 181, "HideActivityIndicator",  METHOD_TYPE_VOID },
    { 182, "IsContextValid",         METHOD_TYPE_BOOLEAN },
    { 183, "runOnUIThread",          METHOD_TYPE_VOID },
    { 184, "getDeviceLanguage",      METHOD_TYPE_OBJECT },
    { 185, "getDeviceName",          METHOD_TYPE_OBJECT },
    { 186, "getDeviceLanguageCountry", METHOD_TYPE_OBJECT },
};

MethodsBoolean methodsBoolean[] = {
    { 100, EglCreate },
    { 101, EglUpdateDisplay },
    { 102, EglActivate },
    { 115, ActivateAccelerometer },
    { 163, FuseFalse }, // CheckPurchases
    { 164, FuseFalse }, // PurchaseIAP
    { 165, FuseFalse }, // IsIapSupported
    { 166, FuseTrue },  // AreSkusRead (nothing to wait for)
    { 170, FuseFalse }, // KC_Available (Kamcord video recording)
    { 182, FuseTrue },  // IsContextValid
};
MethodsByte methodsByte[] = {};
MethodsChar methodsChar[] = {};
MethodsDouble methodsDouble[] = {};
MethodsFloat methodsFloat[] = {};
MethodsInt methodsInt[] = {
    { 111, AudioStart },
    { 112, AudioCreate },
    { 113, AudioGetVolume },
    { 117, DoLicenseCheck },
    { 119, InputDialogShow },
    { 120, InputDialogGetStatus },
    { 129, AdGetSize },
    { 130, AdGetSize },
    { 146, MediaPlay },
    { 147, MediaStop },
    { 148, MediaPause },
    { 149, MediaResume },
    { 151, WebViewOpen },
    { 154, GetScreenInches },
    { 155, GetDeviceTypeHint },
};
MethodsLong methodsLong[] = {};
MethodsObject methodsObject[] = {
    { 103, GetIMEI },
    { 104, GetPhoneNr },
    { 105, GetCountryCode },
    { 106, GetOperatorName },
    { 107, GetModelName },
    { 108, GetPlatformVersion },
    { 116, NewDummyObject },
    { 118, NewDummyObject },
    { 121, InputDialogGetMessage },
    { 122, NewDummyObject },
    { 128, NewDummyObject },
    { 137, NewDummyObject },
    { 140, NewDummyObject },
    { 145, NewDummyObject },
    { 150, NewDummyObject },
    { 156, NewDummyObject },
    { 168, GetPackageVersion },
    { 171, GetObbPath },
    { 184, GetDeviceLanguage },
    { 185, GetDeviceName },
    { 186, GetDeviceLanguageCountry },
};
MethodsShort methodsShort[] = {};
MethodsVoid methodsVoid[] = {
    { 109, LaunchUrl },
    { 110, AudioStop },
    { 114, AudioSetVolume },
    { 123, FbNoop },
    { 124, FbNoop },
    { 125, FbNoop },
    { 126, FbNoop },
    { 127, FbNoop },
    { 131, AdNoop },
    { 132, AdNoop },
    { 133, AdNoop },
    { 134, AdNoop },
    { 135, AdNoop },
    { 136, AdNoop },
    { 138, AdNoop },
    { 139, AdNoop },
    { 141, BillingNoop },
    { 142, BillingNoop },
    { 143, BillingNoop },
    { 144, BillingNoop },
    { 152, WebViewClose },
    { 153, TelemetrySubmit },
    { 157, FbNoop },     // FuseFaceBook.Initialize
    { 160, FuseNoop },   // FlurryBegin
    { 161, FuseNoop },   // FlurryPushKeyValue
    { 162, FuseNoop },   // FlurryEnd
    { 167, FuseNoop },   // Telemetry_Event
    { 169, FuseNoop },   // KC_ShowWatchInterface
    { 180, ShowActivityIndicator },
    { 181, HideActivityIndicator },
    { 183, RunOnUIThread },
};

/*
 * JNI Fields (none known so far)
 */

NameToFieldID nameToFieldId[] = {};

FieldsBoolean fieldsBoolean[] = {};
FieldsByte fieldsByte[] = {};
FieldsChar fieldsChar[] = {};
FieldsDouble fieldsDouble[] = {};
FieldsFloat fieldsFloat[] = {};
FieldsInt fieldsInt[] = {};
FieldsObject fieldsObject[] = {};
FieldsLong fieldsLong[] = {};
FieldsShort fieldsShort[] = {};

__FALSOJNI_IMPL_CONTAINER_SIZES
