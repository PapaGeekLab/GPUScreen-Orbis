// « Écran par la puce » (GPU Screen) : un lanceur libretro pour PS4 dont l'image est agrandie par la puce graphique.
// L'image du jeu, calculée par le processeur, est envoyée à chaque image à la puce (Vulkan : Mesa RADV de Crema,
// écran par ecran_ps4.cpp), puis agrandie plein écran par un shader : pixels nets, net + lissé, lignes de télé ou CRT.
// Cœur : Snes9x (Super Nintendo).
// Jeu : argument « rom=<chemin> » (donné par un lanceur), sinon DOSSIER_APPLI/jeu.txt, sinon le premier jeu de
// DOSSIER_DONNEES/roms/snes. R3 = filtre suivant. Sauvegardes de la cartouche : DOSSIER_DONNEES/snes/sram/<jeu>.srm.
// Journal : DOSSIER_APPLI/log.txt. Si LANCEUR est défini et que le jeu a été donné par « rom= », un double appui sur
// le pavé tactile termine la partie et relance LANCEUR avec « retour=snes ».
#define VK_NO_PROTOTYPES
#include "ecran_ps4.h"
#include <vulkan/vulkan_core.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cstdarg>
#include <ctime>
#include <string>
#include <exception>
#include <typeinfo>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>
#include <strings.h>
#include <pthread.h>
#include <signal.h>
#include <fcntl.h>
#include <orbis/Pad.h>
#include <orbis/AudioOut.h>
#include <orbis/UserService.h>
#include "libretro.h"
#include "shaders.h"
#include "miniz.h"

extern "C" {
void ps4_crash_guest_info() {}
void ps4_crash_guest_regs(int) {}
void ps4_crash_jit_info(int, uint64_t, int) {}
void ps4_crash_note() {}
void ps4_crash_restart() {}
void ps4_recompiler_status(int) {}
void ps4_hang_guest_threads(int) {}
int sceSysmoduleLoadModuleInternal(uint32_t id);
int sceSysmoduleLoadModule(uint16_t id);
int sceSystemServiceLoadExec(const char *path, const char *argv[]);
}
extern "C" VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *pName);

#define VERSION "1.0"
#ifndef DOSSIER_APPLI          // journal, jeu.txt
#define DOSSIER_APPLI "/data/gpuscreen"
#endif
#ifndef DOSSIER_DONNEES        // roms/<console>, <console>/sram, bios
#define DOSSIER_DONNEES "/data/gpuscreen"
#endif
#define DOSSIER DOSSIER_APPLI
#define CONSOLE_ID "snes"
#define DOSSIER_CONSOLE DOSSIER_DONNEES "/" CONSOLE_ID
#define DOSSIER_JEUX DOSSIER_DONNEES "/roms/" CONSOLE_ID

static FILE *g_log;
static pthread_mutex_t g_logMtx = PTHREAD_MUTEX_INITIALIZER;
static void journal(const char *fmt, ...) {
    va_list a; va_start(a, fmt);
    pthread_mutex_lock(&g_logMtx);
    static double t0 = -1; timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    double ms = t.tv_sec * 1000.0 + t.tv_nsec / 1e6; if (t0 < 0) t0 = ms;
    if (g_log) { fprintf(g_log, "[%6.0f] ", ms - t0); vfprintf(g_log, fmt, a); fputc('\n', g_log); fflush(g_log); }
    pthread_mutex_unlock(&g_logMtx);
    va_end(a);
}
static double maintenant() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000.0 + t.tv_nsec / 1e6; }
// Notre propre gestionnaire de plantage (celui de la boîte à outils plante lui-même ici, SIGSYS) :
// seulement write() vers le journal, puis fin. Adresses données comme dans l'ELF (texte chargé à 0x400000).
static int g_logFd = -1;
static void ecrireHex(char *&p, uint64_t v) { const char *h = "0123456789abcdef"; *p++ = '0'; *p++ = 'x'; bool vu = false;
    for (int i = 60; i >= 0; i -= 4) { int d = (v >> i) & 15; if (d || vu || i == 0) { *p++ = h[d]; vu = true; } } }
static void ecrireTxt(char *&p, const char *t) { while (*t) *p++ = *t++; }
static void surPlantage(int sig, siginfo_t *si, void *ctx) {
    char buf[1024], *p = buf;
    const uint64_t *mc = (const uint64_t *)((const char *)ctx + 0x40);   // mcontext : rip = [20], rsp = [23]
    uint64_t rip = mc[20], rsp = mc[23];
    ecrireTxt(p, "PLANTAGE signal "); ecrireHex(p, sig); ecrireTxt(p, " adresse "); ecrireHex(p, (uint64_t)si->si_addr);
    ecrireTxt(p, " rip "); ecrireHex(p, rip); ecrireTxt(p, " (elf "); ecrireHex(p, rip - 0x400000); ecrireTxt(p, ")\npile (elf) :");
    const uint64_t *pile = (const uint64_t *)rsp;
    for (int i = 0; i < 64 && p < buf + 900; i++) { uint64_t v = pile[i]; if (v >= 0x400000 && v < 0x1d00000) { *p++ = ' '; ecrireHex(p, v - 0x400000); } }
    *p++ = '\n';
    if (g_logFd >= 0) write(g_logFd, buf, p - buf);
    _exit(1);
}
static void installerGestionnaire() {
    static char pileSignal[64 * 1024];
    stack_t ss = {}; ss.ss_sp = pileSignal; ss.ss_size = sizeof pileSignal; sigaltstack(&ss, nullptr);
    struct sigaction sa = {}; sa.sa_sigaction = surPlantage; sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&sa.sa_mask);
    const int sigs[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGSYS};
    for (int s2 : sigs) sigaction(s2, &sa, nullptr);
}
// Réservation mémoire C++ : sans ces définitions, « new » vient de la bibliothèque du système (petite
// réserve à part, erreur « plus de mémoire » illisible pour nous, appli coupée). Ici : malloc de la
// boîte à outils (grande réserve de 512 Mo).
#include <new>
void *operator new(size_t n) { void *p = malloc(n ? n : 1); if (!p) { journal("PLUS DE MEMOIRE (%lu octets)", (unsigned long)n); abort(); } return p; }
void *operator new[](size_t n) { return operator new(n); }
void *operator new(size_t n, const std::nothrow_t &) noexcept { return malloc(n ? n : 1); }
void *operator new[](size_t n, const std::nothrow_t &) noexcept { return malloc(n ? n : 1); }
void operator delete(void *p) noexcept { free(p); }
void operator delete[](void *p) noexcept { free(p); }
void operator delete(void *p, size_t) noexcept { free(p); }
void operator delete[](void *p, size_t) noexcept { free(p); }
[[noreturn]] static void attendre();
[[noreturn]] static void attendre() { journal("Fermer avec le bouton PS."); for (;;) sleep(60); }

// ---------------- Son : file circulaire, 48 kHz, rythme ajusté (comme PS1 HD) ----------------
static const int AUDIO_BLOC = 256;
static int16_t g_ring[48000 * 2];
static volatile int g_rd = 0, g_wr = 0;
static pthread_mutex_t g_audioMtx = PTHREAD_MUTEX_INITIALIZER;
static int g_audio = -1;
static volatile long g_trous = 0;
static double g_pas = 32040.0 / 48000.0, g_phase = 0.0;
static int16_t g_prec[2] = {0, 0};
static size_t audioBatch(const int16_t *data, size_t frames) {
    pthread_mutex_lock(&g_audioMtx);
    const int cap = sizeof g_ring / sizeof g_ring[0];
    static double s_moyen = -1;
    const double cible = AUDIO_BLOC * 2 * 12.0;
    double dispo = (double)((g_wr - g_rd + cap) % cap);
    double a = (double)frames / (32000.0 * 3.0); if (a > 1) a = 1;
    s_moyen = s_moyen < 0 ? dispo : s_moyen + a * (dispo - s_moyen);
    double ecart = (s_moyen - cible) / cible; if (ecart > 1) ecart = 1; if (ecart < -1) ecart = -1;
    double pas = g_pas * (1.0 + 0.10 * ecart);
    for (size_t k = 0; k < frames; k++) {
        const int16_t *cur = data + 2 * k;
        while (g_phase < 1.0) {
            int next = (g_wr + 2) % cap;
            if (next == g_rd || (g_wr + 1) % cap == g_rd) break;
            for (int c = 0; c < 2; c++) g_ring[(g_wr + c) % cap] = (int16_t)(g_prec[c] + (cur[c] - g_prec[c]) * g_phase);
            g_wr = next; g_phase += pas;
        }
        if (g_phase >= 1.0) g_phase -= 1.0;
        g_prec[0] = cur[0]; g_prec[1] = cur[1];
    }
    pthread_mutex_unlock(&g_audioMtx);
    return frames;
}
static void audioSample(int16_t l, int16_t r) { int16_t s[2] = {l, r}; audioBatch(s, 1); }
static void *filAudio(void *) {
    static int16_t bloc[AUDIO_BLOC * 2];
    const int cap = sizeof g_ring / sizeof g_ring[0];
    for (;;) {
        pthread_mutex_lock(&g_audioMtx);
        int dispo = (g_wr - g_rd + cap) % cap;
        if (dispo >= AUDIO_BLOC * 2) { for (int i = 0; i < AUDIO_BLOC * 2; i++) { bloc[i] = g_ring[g_rd]; g_rd = (g_rd + 1) % cap; } }
        else { memset(bloc, 0, sizeof bloc); g_trous++; }
        pthread_mutex_unlock(&g_audioMtx);
        sceAudioOutOutput(g_audio, bloc);
    }
    return nullptr;
}

// ---------------- Manette (disposition Super Nintendo) ----------------
static int g_pad = -1;
static uint32_t g_boutons = 0;
static void inputPoll() {
    OrbisPadData pd;
    if (g_pad < 0 || scePadReadState(g_pad, &pd) != 0) return;
    uint32_t b = pd.buttons;
    if (pd.leftStick.x < 64) b |= ORBIS_PAD_BUTTON_LEFT;
    if (pd.leftStick.x > 192) b |= ORBIS_PAD_BUTTON_RIGHT;
    if (pd.leftStick.y < 64) b |= ORBIS_PAD_BUTTON_UP;
    if (pd.leftStick.y > 192) b |= ORBIS_PAD_BUTTON_DOWN;
    g_boutons = b;
}
static int16_t inputState(unsigned port, unsigned device, unsigned, unsigned id) {
    if (port != 0 || device != RETRO_DEVICE_JOYPAD) return 0;
    static const struct { unsigned id; uint32_t b; } table[] = {
        {RETRO_DEVICE_ID_JOYPAD_B, ORBIS_PAD_BUTTON_CROSS}, {RETRO_DEVICE_ID_JOYPAD_A, ORBIS_PAD_BUTTON_CIRCLE},
        {RETRO_DEVICE_ID_JOYPAD_Y, ORBIS_PAD_BUTTON_SQUARE}, {RETRO_DEVICE_ID_JOYPAD_X, ORBIS_PAD_BUTTON_TRIANGLE},
        {RETRO_DEVICE_ID_JOYPAD_L, ORBIS_PAD_BUTTON_L1}, {RETRO_DEVICE_ID_JOYPAD_R, ORBIS_PAD_BUTTON_R1},
        {RETRO_DEVICE_ID_JOYPAD_START, ORBIS_PAD_BUTTON_OPTIONS},
        {RETRO_DEVICE_ID_JOYPAD_SELECT, ORBIS_PAD_BUTTON_L2 | ORBIS_PAD_BUTTON_R2},
        {RETRO_DEVICE_ID_JOYPAD_UP, ORBIS_PAD_BUTTON_UP}, {RETRO_DEVICE_ID_JOYPAD_DOWN, ORBIS_PAD_BUTTON_DOWN},
        {RETRO_DEVICE_ID_JOYPAD_LEFT, ORBIS_PAD_BUTTON_LEFT}, {RETRO_DEVICE_ID_JOYPAD_RIGHT, ORBIS_PAD_BUTTON_RIGHT}};
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
        int16_t m = 0;
        for (auto &t : table) if (g_boutons & t.b) m |= (int16_t)(1 << t.id);
        return m;
    }
    for (auto &t : table) if (t.id == id) return (g_boutons & t.b) ? 1 : 0;
    return 0;
}

// ---------------- Image du cœur : convertie en BGRA 32 bits dans le tampon d'envoi ----------------
static retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static uint32_t *g_envoi = nullptr;          // tampon visible par le processeur (taille max du cœur)
static unsigned g_texW = 0, g_texH = 0;      // taille de l'image sur la puce (taille max du cœur)
static unsigned g_w = 0, g_h = 0;            // taille de la dernière image du cœur
static bool g_nouvelle = false;
static float g_aspect = 4.0f / 3.0f;
static void videoRefresh(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data || !g_envoi) return;           // image identique à la précédente : on remontre l'ancienne
    if (w > g_texW) w = g_texW;
    if (h > g_texH) h = g_texH;
    if (w != g_w || h != g_h) journal("image du coeur : %ux%u", w, h);
    g_w = w; g_h = h; g_nouvelle = true;
    for (unsigned y = 0; y < h; y++) {
        uint32_t *d = g_envoi + (size_t)y * g_texW;
        const uint8_t *s = (const uint8_t *)data + y * pitch;
        if (g_fmt == RETRO_PIXEL_FORMAT_XRGB8888) { memcpy(d, s, w * 4); continue; }
        const uint16_t *s16 = (const uint16_t *)s;
        if (g_fmt == RETRO_PIXEL_FORMAT_RGB565)
            for (unsigned x = 0; x < w; x++) {
                uint32_t p = s16[x], r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
                d[x] = 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
            }
        else
            for (unsigned x = 0; x < w; x++) {
                uint32_t p = s16[x], r = (p >> 10) & 31, g = (p >> 5) & 31, b = p & 31;
                d[x] = 0xFF000000u | ((r << 3 | r >> 2) << 16) | ((g << 3 | g >> 2) << 8) | (b << 3 | b >> 2);
            }
    }
}

// ---------------- libretro : environnement ----------------
static void logCoeur(enum retro_log_level, const char *fmt, ...) {
    char buf[512]; va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    size_t n = strlen(buf); if (n && buf[n - 1] == '\n') buf[n - 1] = 0;
    journal("coeur : %s", buf);
}
static double g_fpsCoeur = 60.0;
static std::vector<std::pair<std::string, std::string>> g_defauts;
static bool environnement(unsigned cmd, void *data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((retro_log_callback *)data)->log = logCoeur; return true;
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = DOSSIER_DONNEES "/bios"; return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = DOSSIER_CONSOLE "/sram"; return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            retro_pixel_format f = *(const retro_pixel_format *)data;
            if (f > RETRO_PIXEL_FORMAT_RGB565) return false;
            g_fmt = f; journal("format des pixels du coeur : %d", (int)f); return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            retro_variable *v = (retro_variable *)data;
            if (!v || !v->key) return false;
            for (auto &d : g_defauts) if (d.first == v->key) { v->value = d.second.c_str(); return true; }
            return false;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
        case RETRO_ENVIRONMENT_SET_VARIABLES: {
            g_defauts.clear();
            for (const retro_variable *v = (const retro_variable *)data; v && v->key; v++) {
                const char *p = v->value ? strstr(v->value, "; ") : nullptr;
                if (!p) continue;
                p += 2; const char *f = strchr(p, '|');
                g_defauts.emplace_back(v->key, f ? std::string(p, f - p) : std::string(p));
            }
            return true;
        }
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
            const retro_system_av_info *av = (const retro_system_av_info *)data;
            if (av->timing.fps > 1) g_fpsCoeur = av->timing.fps;
            if (av->timing.sample_rate > 1000) g_pas = av->timing.sample_rate / 48000.0;
            if (av->geometry.aspect_ratio > 0.1f) g_aspect = av->geometry.aspect_ratio;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_GEOMETRY: {
            const retro_game_geometry *g = (const retro_game_geometry *)data;
            if (g && g->aspect_ratio > 0.1f) g_aspect = g->aspect_ratio;
            return true;
        }
        default: return false;
    }
}

// ---------------- Sauvegarde de la cartouche (pile) ----------------
static std::string g_cheminSram;
static std::vector<uint8_t> g_sramEcrite;
static void lireSram() {
    size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    uint8_t *m = (uint8_t *)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!n || !m) { journal("pas de sauvegarde de cartouche pour ce jeu"); return; }
    FILE *f = fopen(g_cheminSram.c_str(), "rb");
    if (f) { size_t lu = fread(m, 1, n, f); fclose(f); journal("sauvegarde de cartouche lue : %u octets", (unsigned)lu); }
    else journal("pas encore de sauvegarde de cartouche (%u octets)", (unsigned)n);
    g_sramEcrite.assign(m, m + n);
}
static void ecrireSramSiChangee() {
    size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
    uint8_t *m = (uint8_t *)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!n || !m || (g_sramEcrite.size() == n && !memcmp(g_sramEcrite.data(), m, n))) return;
    std::string tmp = g_cheminSram + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    bool ok = f && fwrite(m, 1, n, f) == n;
    if (f) fclose(f);
    ok = ok && rename(tmp.c_str(), g_cheminSram.c_str()) == 0;
    journal("sauvegarde de cartouche ecrite (%u octets) : %s", (unsigned)n, ok ? "ok" : "ECHEC");
    if (ok) g_sramEcrite.assign(m, m + n);
}

// ---------------- Vulkan ----------------
#define FN(n) static PFN_##n n
FN(vkCreateInstance); FN(vkEnumeratePhysicalDevices); FN(vkGetPhysicalDeviceQueueFamilyProperties);
FN(vkGetPhysicalDeviceProperties); FN(vkGetPhysicalDeviceMemoryProperties); FN(vkCreateDevice); FN(vkGetDeviceProcAddr);
FN(vkGetDeviceQueue);
FN(vkCreateImageView); FN(vkCreateRenderPass); FN(vkCreateFramebuffer); FN(vkCreateShaderModule); FN(vkCreatePipelineLayout);
FN(vkCreateGraphicsPipelines); FN(vkCreateDescriptorSetLayout); FN(vkCreateDescriptorPool); FN(vkAllocateDescriptorSets);
FN(vkUpdateDescriptorSets); FN(vkCreateSampler); FN(vkCreateImage); FN(vkGetImageMemoryRequirements); FN(vkAllocateMemory);
FN(vkBindImageMemory); FN(vkCreateBuffer); FN(vkGetBufferMemoryRequirements); FN(vkBindBufferMemory); FN(vkMapMemory);
FN(vkCreateCommandPool); FN(vkAllocateCommandBuffers); FN(vkBeginCommandBuffer); FN(vkEndCommandBuffer); FN(vkCmdPipelineBarrier);
FN(vkCmdCopyBufferToImage); FN(vkCmdBeginRenderPass); FN(vkCmdEndRenderPass); FN(vkCmdBindPipeline); FN(vkCmdBindDescriptorSets);
FN(vkCmdPushConstants); FN(vkCmdDraw); FN(vkQueueSubmit); FN(vkCreateFence); FN(vkWaitForFences); FN(vkResetFences);
FN(vkCreateSemaphore); FN(vkResetCommandBuffer); FN(vkDeviceWaitIdle);

#define CHK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { journal("ECHEC %s : %d", #x, (int)r_); return false; } } while (0)

static VkDevice g_dev; static VkQueue g_q; static VkExtent2D g_ext; static EcranPS4 g_ecran;
static std::vector<VkFramebuffer> g_fb; static VkRenderPass g_rp; static VkPipeline g_pipe; static VkPipelineLayout g_pl;
static VkDescriptorSet g_ds; static VkImage g_tex; static VkBuffer g_stg; static VkCommandBuffer g_cmd;
static VkFence g_fence;

static uint32_t typeMemoire(VkPhysicalDevice pd, uint32_t bits, VkMemoryPropertyFlags f) {
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & f) == f) return i;
    return UINT32_MAX;
}

static bool initVulkan() {
    auto gipa = vk_icdGetInstanceProcAddr;
    vkCreateInstance = (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
    if (!vkCreateInstance) { journal("pas de vkCreateInstance"); return false; }
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "gpuscreen", 1, "gpuscreen", 1, VK_API_VERSION_1_1};
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app, 0, nullptr, 0, nullptr};
    VkInstance inst; CHK(vkCreateInstance(&ici, nullptr, &inst));
#define GI(n) n = (PFN_##n)gipa(inst, #n); if (!n) { journal("fonction absente : %s", #n); return false; }
    GI(vkEnumeratePhysicalDevices); GI(vkGetPhysicalDeviceQueueFamilyProperties); GI(vkGetPhysicalDeviceProperties);
    GI(vkGetPhysicalDeviceMemoryProperties); GI(vkCreateDevice); GI(vkGetDeviceProcAddr);
    uint32_t n = 1; VkPhysicalDevice pd;
    if (vkEnumeratePhysicalDevices(inst, &n, &pd) < 0 || !n) { journal("pas de puce"); return false; }
    VkPhysicalDeviceProperties pp; vkGetPhysicalDeviceProperties(pd, &pp);
    journal("puce : %s", pp.deviceName);
    uint32_t nq = 0; vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, nullptr);
    std::vector<VkQueueFamilyProperties> qf(nq); vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qf.data());
    uint32_t fam = 0; while (fam < nq && !(qf[fam].queueFlags & VK_QUEUE_GRAPHICS_BIT)) fam++;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, fam, 1, &prio};
    VkDeviceCreateInfo dci = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, nullptr, 0, 1, &qci, 0, nullptr, 0, nullptr, nullptr};
    CHK(vkCreateDevice(pd, &dci, nullptr, &g_dev));
    VkDevice dev = g_dev;
#define GD(n) n = (PFN_##n)vkGetDeviceProcAddr(dev, #n); if (!n) { journal("fonction absente : %s", #n); return false; }
    GD(vkGetDeviceQueue);
    GD(vkCreateImageView); GD(vkCreateRenderPass); GD(vkCreateFramebuffer); GD(vkCreateShaderModule); GD(vkCreatePipelineLayout);
    GD(vkCreateGraphicsPipelines); GD(vkCreateDescriptorSetLayout); GD(vkCreateDescriptorPool); GD(vkAllocateDescriptorSets);
    GD(vkUpdateDescriptorSets); GD(vkCreateSampler); GD(vkCreateImage); GD(vkGetImageMemoryRequirements); GD(vkAllocateMemory);
    GD(vkBindImageMemory); GD(vkCreateBuffer); GD(vkGetBufferMemoryRequirements); GD(vkBindBufferMemory); GD(vkMapMemory);
    GD(vkCreateCommandPool); GD(vkAllocateCommandBuffers); GD(vkBeginCommandBuffer); GD(vkEndCommandBuffer); GD(vkCmdPipelineBarrier);
    GD(vkCmdCopyBufferToImage); GD(vkCmdBeginRenderPass); GD(vkCmdEndRenderPass); GD(vkCmdBindPipeline); GD(vkCmdBindDescriptorSets);
    GD(vkCmdPushConstants); GD(vkCmdDraw); GD(vkQueueSubmit); GD(vkCreateFence); GD(vkWaitForFences); GD(vkResetFences);
    GD(vkCreateSemaphore); GD(vkResetCommandBuffer); GD(vkDeviceWaitIdle);
    vkGetDeviceQueue(dev, fam, 0, &g_q);

    // écran : nos trois images données à VideoOut (ecran_ps4.cpp)
    if (!ecranOuvrir(inst, gipa, pd, dev, &g_ecran, journal)) return false;
    g_ext = g_ecran.taille;
    journal("ecran %ux%u a %.2f Hz", g_ext.width, g_ext.height, g_ecran.hertz);
    const uint32_t ni = ECRAN_IMAGES; VkImage *simg = g_ecran.image;
    struct { VkFormat format; } fmts[1] = {{g_ecran.format}};
    VkAttachmentDescription att = {0, fmts[0].format, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE,
        VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp = {0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, nullptr, 1, &ref, nullptr, nullptr, 0, nullptr};
    VkRenderPassCreateInfo rpci = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, nullptr, 0, 1, &att, 1, &sp, 0, nullptr};
    CHK(vkCreateRenderPass(dev, &rpci, nullptr, &g_rp));
    g_fb.resize(ni);
    for (uint32_t i = 0; i < ni; i++) {
        VkImageViewCreateInfo vci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, simg[i], VK_IMAGE_VIEW_TYPE_2D, fmts[0].format,
            {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VkImageView v; CHK(vkCreateImageView(dev, &vci, nullptr, &v));
        VkFramebufferCreateInfo fci = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, g_rp, 1, &v, g_ext.width, g_ext.height, 1};
        CHK(vkCreateFramebuffer(dev, &fci, nullptr, &g_fb[i]));
    }

    // image du jeu sur la puce (taille max du cœur) + tampon d'envoi visible par le processeur
    VkImageCreateInfo tci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, nullptr, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_B8G8R8A8_UNORM, {g_texW, g_texH, 1}, 1, 1,
        VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, nullptr, VK_IMAGE_LAYOUT_UNDEFINED};
    CHK(vkCreateImage(dev, &tci, nullptr, &g_tex));
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(dev, g_tex, &mr);
    VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size, typeMemoire(pd, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
    VkDeviceMemory texMem; CHK(vkAllocateMemory(dev, &mai, nullptr, &texMem)); CHK(vkBindImageMemory(dev, g_tex, texMem, 0));
    VkBufferCreateInfo bci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, nullptr, 0, (VkDeviceSize)g_texW * g_texH * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, nullptr};
    CHK(vkCreateBuffer(dev, &bci, nullptr, &g_stg));
    vkGetBufferMemoryRequirements(dev, g_stg, &mr);
    mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size,
           typeMemoire(pd, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    VkDeviceMemory stgMem; CHK(vkAllocateMemory(dev, &mai, nullptr, &stgMem)); CHK(vkBindBufferMemory(dev, g_stg, stgMem, 0));
    CHK(vkMapMemory(dev, stgMem, 0, VK_WHOLE_SIZE, 0, (void **)&g_envoi));
    memset(g_envoi, 0, (size_t)g_texW * g_texH * 4);
    VkImageViewCreateInfo tvci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, nullptr, 0, g_tex, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_B8G8R8A8_UNORM,
        {}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    VkImageView texView; CHK(vkCreateImageView(dev, &tvci, nullptr, &texView));
    VkSamplerCreateInfo smci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; smci.magFilter = smci.minFilter = VK_FILTER_LINEAR;
    smci.addressModeU = smci.addressModeV = smci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler smp; CHK(vkCreateSampler(dev, &smci, nullptr, &smp));

    VkDescriptorSetLayoutBinding dsb = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo dslci = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsb};
    VkDescriptorSetLayout dsl; CHK(vkCreateDescriptorSetLayout(dev, &dslci, nullptr, &dsl));
    VkDescriptorPoolSize dps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo dpci = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 1, 1, &dps};
    VkDescriptorPool dpool; CHK(vkCreateDescriptorPool(dev, &dpci, nullptr, &dpool));
    VkDescriptorSetAllocateInfo dsai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, dpool, 1, &dsl};
    CHK(vkAllocateDescriptorSets(dev, &dsai, &g_ds));
    VkDescriptorImageInfo dii = {smp, texView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet wds = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, g_ds, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &dii, nullptr, nullptr};
    vkUpdateDescriptorSets(dev, 1, &wds, 0, nullptr);

    VkShaderModuleCreateInfo smv = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(vs_spv), vs_spv};
    VkShaderModuleCreateInfo smf = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(fs_spv), fs_spv};
    VkShaderModule vs, fs; CHK(vkCreateShaderModule(dev, &smv, nullptr, &vs)); CHK(vkCreateShaderModule(dev, &smf, nullptr, &fs));
    VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 48};
    VkPipelineLayoutCreateInfo plci = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &dsl, 1, &pcr};
    CHK(vkCreatePipelineLayout(dev, &plci, nullptr, &g_pl));
    VkPipelineShaderStageCreateInfo st[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr}};
    VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport vp = {0, 0, (float)g_ext.width, (float)g_ext.height, 0, 1}; VkRect2D sc = {{0, 0}, g_ext};
    VkPipelineViewportStateCreateInfo vps = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, &vp, 1, &sc};
    VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO}; rs.lineWidth = 1; rs.cullMode = VK_CULL_MODE_NONE;
    VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO}; ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {}; cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO}; cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo gpci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, nullptr, 0, 2, st, &vi, &ia, nullptr, &vps, &rs, &ms,
        nullptr, &cb, nullptr, g_pl, g_rp, 0, VK_NULL_HANDLE, -1};
    double t0 = maintenant();
    CHK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, nullptr, &g_pipe));
    journal("programme de la puce pret en %.1f ms", maintenant() - t0);

    VkCommandPoolCreateInfo cpci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, fam};
    VkCommandPool cp; CHK(vkCreateCommandPool(dev, &cpci, nullptr, &cp));
    VkCommandBufferAllocateInfo cbai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, cp, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    CHK(vkAllocateCommandBuffers(dev, &cbai, &g_cmd));
    VkFenceCreateInfo fci = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    CHK(vkCreateFence(dev, &fci, nullptr, &g_fence));
    return true;
}

// Une image à l'écran : envoi de la dernière image du cœur (si nouvelle), puis dessin plein écran filtré.
static int g_filtre = 3;
static bool g_texPrete = false;
static bool presenter() {
    if (vkWaitForFences(g_dev, 1, &g_fence, VK_TRUE, UINT64_MAX) != VK_SUCCESS) return false;
    vkResetFences(g_dev, 1, &g_fence);
    uint32_t idx = ecranProchaine();
    vkResetCommandBuffer(g_cmd, 0);
    VkCommandBufferBeginInfo cbbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vkBeginCommandBuffer(g_cmd, &cbbi);
    if (g_nouvelle || !g_texPrete) {
        VkImageMemoryBarrier b1 = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
            g_texPrete ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, g_tex, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b1);
        VkBufferImageCopy reg = {0, g_texW, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {g_texW, g_texH, 1}};
        vkCmdCopyBufferToImage(g_cmd, g_stg, g_tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
        VkImageMemoryBarrier b2 = b1; b2.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; b2.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b2.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b2.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b2);
        g_nouvelle = false; g_texPrete = true;
    }
    VkRenderPassBeginInfo rpbi = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, nullptr, g_rp, g_fb[idx], {{0, 0}, g_ext}, 0, nullptr};
    vkCmdBeginRenderPass(g_cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pipe);
    vkCmdBindDescriptorSets(g_cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g_pl, 0, 1, &g_ds, 0, nullptr);
    // toute la hauteur de l'écran, largeur selon les proportions du jeu
    float dh = (float)g_ext.height, dw = dh * g_aspect;
    if (dw > g_ext.width) { dw = (float)g_ext.width; dh = dw / g_aspect; }
    float push[12] = {(g_ext.width - dw) / 2, (g_ext.height - dh) / 2, dw, dh,
                      (float)g_filtre, (float)(g_w ? g_w : 256), (float)(g_h ? g_h : 224), 0,
                      (float)g_texW, (float)g_texH, 0, 0};
    vkCmdPushConstants(g_cmd, g_pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
    vkCmdDraw(g_cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(g_cmd);
    vkEndCommandBuffer(g_cmd);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, nullptr, 0, nullptr, nullptr, 1, &g_cmd, 0, nullptr};
    if (vkQueueSubmit(g_q, 1, &si, g_fence) != VK_SUCCESS) { journal("ECHEC envoi"); return false; }
    if (!ecranMontrer(idx, g_q)) { journal("ECHEC flip de l'image %u", idx); return false; }
    return true;
}

// ---------------- Jeu à lancer ----------------
static bool g_depuisLanceur = false;
static bool extensionJeu(const char *n) {
    const char *p = strrchr(n, '.');
    return p && (!strcasecmp(p, ".sfc") || !strcasecmp(p, ".smc") || !strcasecmp(p, ".zip") || !strcasecmp(p, ".fig") || !strcasecmp(p, ".swc"));
}
static std::string choisirJeu(int argc, char **argv) {
    for (int i = 0; i < argc; i++)
        if (argv[i] && !strncmp(argv[i], "rom=", 4)) { g_depuisLanceur = true; return argv[i] + 4; }
    if (FILE *f = fopen(DOSSIER "/jeu.txt", "r")) {
        char l[512] = {0};
        if (fgets(l, sizeof l, f)) l[strcspn(l, "\r\n")] = 0;
        fclose(f);
        if (l[0]) return l[0] == '/' ? std::string(l) : std::string(DOSSIER_JEUX "/") + l;
    }
    DIR *d = opendir(DOSSIER_JEUX);
    if (!d) return "";
    std::string premier;
    while (dirent *e = readdir(d))
        if (extensionJeu(e->d_name)) { std::string c = std::string(DOSSIER_JEUX "/") + e->d_name; if (premier.empty() || c < premier) premier = c; }
    closedir(d);
    return premier;
}
// Le jeu en mémoire : décompressé s'il est dans un .zip (premier fichier .sfc/.smc/.fig/.swc trouvé).
static std::vector<uint8_t> g_rom;
static std::string g_nomRom;
static bool chargerRom(const std::string &chemin) {
    const char *p = strrchr(chemin.c_str(), '.');
    if (p && !strcasecmp(p, ".zip")) {
        mz_zip_archive zip; memset(&zip, 0, sizeof zip);
        if (!mz_zip_reader_init_file(&zip, chemin.c_str(), 0)) { journal("zip illisible"); return false; }
        int n = (int)mz_zip_reader_get_num_files(&zip);
        for (int i = 0; i < n && g_rom.empty(); i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory || !extensionJeu(st.m_filename)) continue;
            size_t taille = 0;
            void *d = mz_zip_reader_extract_to_heap(&zip, i, &taille, 0);
            if (d) { g_rom.assign((uint8_t *)d, (uint8_t *)d + taille); mz_free(d); g_nomRom = st.m_filename; }
        }
        mz_zip_reader_end(&zip);
        if (g_rom.empty()) { journal("aucun jeu Super Nintendo dans le zip"); return false; }
    } else {
        FILE *f = fopen(chemin.c_str(), "rb");
        if (!f) { journal("fichier introuvable"); return false; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        g_rom.resize(n > 0 ? n : 0);
        size_t lu = fread(g_rom.data(), 1, g_rom.size(), f); fclose(f);
        if (lu != g_rom.size()) { journal("lecture incomplete"); return false; }
        const char *b = strrchr(chemin.c_str(), '/'); g_nomRom = b ? b + 1 : chemin;
    }
    journal("jeu en memoire : %s (%u octets)", g_nomRom.c_str(), (unsigned)g_rom.size());
    return true;
}
static const char *NOMS_FILTRES[4] = {"pixels nets", "net + lisse", "lignes de tele", "CRT"};

int main(int argc, char **argv) {
    mkdir(DOSSIER, 0777); mkdir(DOSSIER_CONSOLE, 0777); mkdir(DOSSIER_CONSOLE "/sram", 0777);
    g_log = fopen(DOSSIER "/log.txt", "w");
    if (g_log) g_logFd = fileno(g_log);
    installerGestionnaire();
    journal("Ecran par la puce v%s (Snes9x)", VERSION);
    static const struct { const char *nom; uint32_t id; bool interne; } mods[] = {
        {"SystemService", 0x80000010, true}, {"UserService", 0x80000011, true}, {"VideoOut", 0x80000022, true},
        {"AudioOut", 0x80000001, true}, {"Pad", 0x80000024, true}, {"Net", 0x8000001C, true}, {"NetCtl", 0x80000009, true},
        {"Ssl", 0x8000000B, true}, {"Http", 0x8000000A, true}, {"Random", 0x00BA, false}};
    for (auto &m : mods) {
        int rc = m.interne ? sceSysmoduleLoadModuleInternal(m.id) : sceSysmoduleLoadModule((uint16_t)m.id);
        if (rc) journal("module %s : echec %#x", m.nom, (unsigned)rc);
    }
    if (FILE *f = fopen(DOSSIER_CONSOLE "/filtre_puce.txt", "r")) { int v; if (fscanf(f, "%d", &v) == 1 && v >= 0 && v <= 3) g_filtre = v; fclose(f); }
    journal("filtre : %s", NOMS_FILTRES[g_filtre]);

    OrbisUserServiceInitializeParams up; up.priority = 700; sceUserServiceInitialize(&up);
    int user = 0; sceUserServiceGetInitialUser(&user);
    if (scePadInit() == 0) g_pad = scePadOpen(user, 0, 0, nullptr);
    sceAudioOutInit();
    g_audio = sceAudioOutOpen(ORBIS_USER_SERVICE_USER_ID_SYSTEM, ORBIS_AUDIO_OUT_PORT_TYPE_MAIN, 0, AUDIO_BLOC, 48000,
                              ORBIS_AUDIO_OUT_PARAM_FORMAT_S16_STEREO);
    journal("manette %d, son %d", g_pad, g_audio);
    pthread_t ta; pthread_create(&ta, nullptr, filAudio, nullptr);

    std::string jeu = choisirJeu(argc, argv);
    if (jeu.empty()) { journal("aucun jeu trouve dans %s", DOSSIER_JEUX); attendre(); }
    journal("jeu : %s", jeu.c_str());
    const char *base = strrchr(jeu.c_str(), '/');
    g_cheminSram = std::string(DOSSIER_CONSOLE "/sram/") + (base ? base + 1 : jeu.c_str()) + ".srm";

    retro_set_environment(environnement);
    retro_set_video_refresh(videoRefresh);
    retro_set_audio_sample(audioSample);
    retro_set_audio_sample_batch(audioBatch);
    retro_set_input_poll(inputPoll);
    retro_set_input_state(inputState);
    retro_init();
    if (!chargerRom(jeu)) attendre();
    retro_game_info gi = {jeu.c_str(), g_rom.data(), g_rom.size(), nullptr};
    double t0 = maintenant();
    bool charge = false;
    try { charge = retro_load_game(&gi); }
    catch (const std::exception &e) { journal("ERREUR C++ dans retro_load_game : %s (%s)", e.what(), typeid(e).name()); attendre(); }
    catch (...) { journal("ERREUR C++ inconnue dans retro_load_game"); attendre(); }
    if (!charge) { journal("le coeur refuse le jeu"); attendre(); }
    retro_system_av_info av; retro_get_system_av_info(&av);
    if (av.timing.fps > 1) g_fpsCoeur = av.timing.fps;
    if (av.timing.sample_rate > 1000) g_pas = av.timing.sample_rate / 48000.0;
    if (av.geometry.aspect_ratio > 0.1f) g_aspect = av.geometry.aspect_ratio;
    g_texW = av.geometry.max_width ? av.geometry.max_width : 512;
    g_texH = av.geometry.max_height ? av.geometry.max_height : 480;
    journal("jeu charge en %.0f ms : %.2f images/s, son %.0f Hz, taille max %ux%u, proportions %.3f",
            maintenant() - t0, g_fpsCoeur, av.timing.sample_rate, g_texW, g_texH, g_aspect);
    lireSram();
    if (!initVulkan()) { journal("echec de la mise en route de la puce graphique"); attendre(); }
    journal("puce prete, le jeu demarre");

    // rythme : l'écran tourne à 60 Hz ; le cœur avance selon son propre rythme (60,1 en NTSC, 50 en PAL)
    double reserve = 0, debutBloc = maintenant(), cumulCoeur = 0, pireCoeur = 0, derniereSram = maintenant();
    long images = 0, imagesBloc = 0, toursCoeur = 0;
    uint32_t avant = 0; double dernierAppui = -10000;
    for (;;) {
        reserve += g_fpsCoeur / 60.0;
        while (reserve >= 1.0) {
            double a = maintenant();
            retro_run();
            double c = maintenant() - a;
            cumulCoeur += c; if (c > pireCoeur) pireCoeur = c;
            toursCoeur++; reserve -= 1.0;
            if (reserve > 2.0) reserve = 0;      // retard trop grand (chargement) : on n'essaie pas de rattraper
        }
        if (!presenter()) break;
        images++; imagesBloc++;
        if (images == 1) journal("premiere image affichee");

        uint32_t b = g_boutons, appui = b & ~avant; avant = b;
        if (appui & ORBIS_PAD_BUTTON_R3) {
            g_filtre = (g_filtre + 1) % 4;
            journal("filtre : %s", NOMS_FILTRES[g_filtre]);
            if (FILE *f = fopen(DOSSIER_CONSOLE "/filtre_puce.txt", "w")) { fprintf(f, "%d\n", g_filtre); fclose(f); }
        }
#ifdef LANCEUR
        if ((appui & ORBIS_PAD_BUTTON_TOUCH_PAD) && g_depuisLanceur) {
            double t2 = maintenant();
            if (t2 - dernierAppui < 700) { journal("double appui sur le pave tactile : fin de la partie"); break; }
            dernierAppui = t2;
        }
#endif
        double t = maintenant();
        if (t - derniereSram >= 10000) { ecrireSramSiChangee(); derniereSram = t; }
        if (t - debutBloc >= 5000) {
            journal("%.1f images/s a l'ecran, coeur %.1f tours/s ; coeur %.2f ms par tour (pire %.1f) ; image %ux%u ; filtre %s ; silences %ld",
                    imagesBloc * 1000.0 / (t - debutBloc), toursCoeur * 1000.0 / (t - debutBloc), cumulCoeur / (toursCoeur ? toursCoeur : 1),
                    pireCoeur, g_w, g_h, NOMS_FILTRES[g_filtre], (long)g_trous);
            debutBloc = t; imagesBloc = 0; toursCoeur = 0; cumulCoeur = 0; pireCoeur = 0;
        }
    }
    ecrireSramSiChangee();
    vkDeviceWaitIdle(g_dev);
    retro_unload_game();
    journal("jeu arrete");
#ifdef LANCEUR
    if (g_depuisLanceur) {
        static const char *args[] = {"retour=" CONSOLE_ID, nullptr};
        journal("retour au lanceur");
        int rc = sceSystemServiceLoadExec(LANCEUR, args);
        journal("ECHEC du retour (code %x)", rc);
    }
#endif
    attendre();
}
