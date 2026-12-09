#include "gemma_radio.h"
#include "gemma_ritual.h"
#include "gemma_wakeword.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WW_FIX_DIR
#define WW_FIX_DIR "../wakeword/fixtures"
#endif

static int g_fails;

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL %s\n", msg);
        g_fails++;
    }
}

static void run_until(gemma_t *g, gemma_state_t want, uint32_t cap_ms)
{
    uint32_t n = 0;
    while (g->state != want && n < cap_ms) {
        gemma_step(g, 10);
        n += 10;
    }
}

static int load_pcm(const char *name, int16_t **out, int *n)
{
    char path[512];
    FILE *f;
    long bytes;
    snprintf(path, sizeof(path), "%s/%s", WW_FIX_DIR, name);
    f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "missing %s\n", path);
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    bytes = ftell(f);
    if (bytes < 2) {
        fclose(f);
        return -1;
    }
    fseek(f, 0, SEEK_SET);
    *out = malloc((size_t)bytes);
    if (!*out || fread(*out, 1, (size_t)bytes, f) != (size_t)bytes) {
        fclose(f);
        free(*out);
        return -1;
    }
    fclose(f);
    *n = (int)(bytes / 2);
    return 0;
}

static int run_clip(const char *name, int thr, int *peak3)
{
    int16_t *pcm = NULL;
    int n = 0;
    int det = 0;
    int score = 0;
    int off = 0;
    ww_listener_t w;
    if (load_pcm(name, &pcm, &n) != 0) {
        return -1;
    }
    ww_listener_init(&w);
    while (off < n) {
        int chunk = n - off;
        if (chunk > 160) {
            chunk = 160;
        }
        if (ww_listener_push(&w, pcm + off, chunk, thr, &score)) {
            det = 1;
        }
        off += chunk;
    }
    if (peak3) {
        *peak3 = w.peak3;
    }
    free(pcm);
    return det;
}

static void test_clips(void)
{
    int thr = ww_default_threshold_milli();
    int peak_yes = 0;
    int peak_no = 0;
    int det_yes;
    int det_no;
    expect(!ww_model_is_placeholder(), "shipped weights are a trained model");
    expect(thr > 0 && thr <= 1000, "threshold is a probability in milli");
    det_yes = run_clip("chintu.raw", thr, &peak_yes);
    det_no = run_clip("other.raw", thr, &peak_no);
    expect(det_yes == 1, "Chintu clip crosses the default threshold");
    expect(det_no == 0, "non-Chintu clip stays under the default threshold");
    expect(peak_yes >= thr && peak_no < thr, "peak3 agrees with the decision");
    expect(run_clip("chintu.raw", 0, NULL) == 1, "threshold 0 accepts the clip");
    expect(run_clip("chintu.raw", 1001, NULL) == 0, "threshold above 1000 never fires");
    printf("wake thr=%d chintu_peak3=%d other_peak3=%d\n", thr, peak_yes, peak_no);
}

static void test_detection_uses_wake_trigger(void)
{
    gemma_t g;
    int det = run_clip("chintu.raw", ww_default_threshold_milli(), NULL);
    int ignored;
    expect(det == 1, "fixture detected");
    gemma_init(&g, 1, 42);
    run_until(&g, G_CHARGING, 5000);
    expect(g.state == G_CHARGING, "docked boot is charging-sleep");
    if (det) {
        gemma_trigger(&g, GEMMA_TRIG_WAKE);
    }
    expect(g.state == G_STIR, "a detection from charging-sleep starts the ritual");
    expect(g.speech_events == 0, "the wake word does not speak");
    run_until(&g, G_YAWN, 20000);
    ignored = g.ignored;
    gemma_trigger(&g, GEMMA_TRIG_WAKE);
    expect(g.state == G_YAWN, "a detection during the yawn is ignored");
    expect(g.ignored == ignored + 1, "mid-ritual detection counts as ignored");
    run_until(&g, G_CHARGING, 20000);
    expect(g.state == G_CHARGING, "still docked, so the wake returns to charging-sleep");
    expect(g.speech_events == 0, "still wordless");
}

static void test_prov(void)
{
    gemma_prov_t p;
    uint8_t mac[6] = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60};
    char pop[8];
    char name[16];
    uint32_t elapsed;
    int got;
    int i;
    gemma_pop_from_mac(mac, pop);
    gemma_prov_service_name(mac, name);
    expect(strcmp(pop, "507050") == 0, "pop is the xor of the MAC halves");
    expect(strcmp(name, "PROV_405060") == 0, "BLE name is PROV_ plus the last three bytes");

    gemma_prov_init(&p, 0);
    expect(p.state == GEMMA_PROV_ADVERTISING, "unprovisioned advertises");
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_NONE) == 0, "no join before credentials");
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_CRED) == 1, "credentials request one join");

    gemma_prov_init(&p, 1);
    expect(gemma_prov_step(&p, 20, 1, GEMMA_PROV_EV_NONE) == 0, "ritual suppresses the join");
    expect(p.suppressed > 0, "suppressed count moves");
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_NONE) == 1, "join resumes after the ritual");
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_GOT_IP) == 0, "online does not reconnect");
    expect(p.state == GEMMA_PROV_ONLINE, "got ip is online");
    expect(gemma_prov_step(&p, 20, 1, GEMMA_PROV_EV_NONE) == 0, "ritual drops the link");
    expect(p.state == GEMMA_PROV_CONNECTING, "online becomes a pending rejoin");
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_NONE) == 1, "rejoin after the ritual");

    gemma_prov_init(&p, 1);
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_NONE) == 1, "first join");
    gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_FAIL);
    expect(p.backoff_ms == 1000, "first failure waits 1 s");
    elapsed = 0;
    got = 0;
    while (!got && elapsed < 5000) {
        got = gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_NONE);
        elapsed += 20;
    }
    expect(got == 1 && elapsed == 1000, "backoff of 1 s then one join");
    gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_FAIL);
    expect(p.backoff_ms == 2000, "second failure waits 2 s");
    for (i = 0; i < 5; i++) {
        gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_FAIL);
    }
    expect(p.backoff_ms == GEMMA_WIFI_BACKOFF_MAX_MS, "backoff caps at 60 s");

    gemma_prov_reset(&p);
    expect(p.state == GEMMA_PROV_ADVERTISING && p.provisioned == 0, "wifi reset forgets credentials");
    expect(gemma_prov_step(&p, 20, 0, GEMMA_PROV_EV_NONE) == 0, "reset does not join");
}

static void test_ota_gate(void)
{
    gemma_state_t blocked[] = {
        G_BOOT, G_SLEEP, G_CHARGING, G_DROWSY, G_STIR, G_FLUTTER, G_YAWN, G_LOOK, G_FOUND
    };
    size_t i;
    const char *sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    char version[32];
    char url[128];
    char got_sha[80];
    const char *manifest =
        "{\n  \"version\": \"1.2.0\",\n  \"url\": \"https://github.com/example/gemma/releases/download/v1.2.0/gemma-wakes-up.bin\",\n"
        "  \"sha256\": \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n}\n";
    expect(gemma_ota_allowed(G_IDLE, 1), "idle on power may update");
    expect(gemma_ota_allowed(G_DIZZY, 1), "dizzy is still awake");
    expect(!gemma_ota_allowed(G_IDLE, 0), "battery idle is refused");
    for (i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++) {
        expect(!gemma_ota_allowed(blocked[i], 1), gemma_state_name(blocked[i]));
    }
    expect(strcmp(gemma_ota_refuse_reason(G_YAWN, 1), "in the wake ritual") == 0, "ritual reason");
    expect(strcmp(gemma_ota_refuse_reason(G_CHARGING, 1), "asleep") == 0, "charging-sleep is asleep");
    expect(strcmp(gemma_ota_refuse_reason(G_SLEEP, 1), "asleep") == 0, "battery sleep is asleep");
    expect(strcmp(gemma_ota_refuse_reason(G_IDLE, 0), "on battery") == 0, "battery reason");
    expect(gemma_on_power(0, 1, 0) == 1, "charge 0 still sees USB VBUS");
    expect(gemma_on_power(0, 0, 0) == 0, "no VBUS and no charger is battery");
    expect(gemma_on_power(1, 0, 0) == 1, "charge 1 forces dock power");
    expect(gemma_on_power(-1, 0, 1) == 1, "auto mode trusts the charger bit");

    expect(gemma_version_newer("1.0.0", "1.0.1"), "patch is newer");
    expect(!gemma_version_newer("1.0.0", "1.0.0"), "same version is not newer");
    expect(gemma_version_newer("1.2.9", "1.2.10"), "numeric compare, not text");
    expect(!gemma_version_newer("1.10.0", "1.9.9"), "older manifest is not newer");
    expect(gemma_version_newer("1.2.0", "v1.3.0"), "optional leading v");
    expect(gemma_version_newer("1.2", "1.2.1"), "missing component is zero");
    expect(!gemma_version_newer("1.0.0", "nope"), "garbage is not newer");

    expect(gemma_manifest_parse(manifest, version, sizeof(version), url, sizeof(url), got_sha, sizeof(got_sha)),
           "manifest parses");
    expect(strcmp(version, "1.2.0") == 0, "manifest version");
    expect(gemma_url_is_https(url), "manifest url is https");
    expect(strcmp(got_sha, sha) == 0, "manifest sha256");
    expect(!gemma_manifest_parse("{\"version\":\"1.0.0\",\"url\":\"http://insecure/a.bin\",\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}",
                                 version, sizeof(version), url, sizeof(url), got_sha, sizeof(got_sha)),
           "http manifest is rejected");
    expect(!gemma_manifest_parse("{\"version\":\"1.0.0\"}", version, sizeof(version), url, sizeof(url), got_sha, sizeof(got_sha)),
           "incomplete manifest is rejected");

    expect(!gemma_boot_is_healthy(14999, 1, 0), "14.9 s is not a healthy boot");
    expect(gemma_boot_is_healthy(GEMMA_OTA_HEALTH_MS, 1, 0), "15 s with a good init is healthy");
    expect(!gemma_boot_is_healthy(GEMMA_OTA_HEALTH_MS, 0, 0), "failed init is not healthy");
    expect(!gemma_boot_is_healthy(GEMMA_OTA_HEALTH_MS, 1, 1), "a fault blocks the valid mark");
}

int main(void)
{
    test_clips();
    test_detection_uses_wake_trigger();
    test_prov();
    test_ota_gate();
    if (g_fails) {
        fprintf(stderr, "%d failed\n", g_fails);
        return 1;
    }
    printf("all radio and wake-word checks passed\n");
    return 0;
}
