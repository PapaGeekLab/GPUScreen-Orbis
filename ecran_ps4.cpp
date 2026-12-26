// Écran de la PS4 pour une appli Vulkan : voir ecran_ps4.h. Licence MIT (voir LICENSE-MIT).
//
// Principe :
//  - VideoOut (sceVideoOutOpen) affiche des tampons qu'on lui donne (sceVideoOutRegisterBuffers) ;
//    sur la PS4, l'adresse vue par la puce est celle vue par le processeur, donc une image Vulkan
//    linéaire dans de la mémoire visible par le processeur peut servir de tampon d'écran.
//  - Les tampons doivent commencer sur une frontière de 2 Mo.
//  - Le pilote de Crema sait mettre un flip dans la file de la puce, derrière tout ce qui a déjà été
//    envoyé (ac_ps4_submit_flip) : pas besoin de sémaphore ni d'attendre la puce sur le processeur.
//  - Chaque flip porte un numéro croissant ; VideoOut dit quel numéro est à l'écran, ce qui permet
//    de savoir quand une image peut être redessinée.
#include "ecran_ps4.h"

#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>
#include <cstdint>

extern "C" int ac_ps4_submit_flip(int video, unsigned buffer, unsigned mode, int64_t arg);   // Crema (port Mesa)

#ifndef ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB
#define ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB 0x80000000   // ordre B, G, R, A en mémoire
#endif

static const VkDeviceSize ALIGNEMENT_ECRAN = 2u << 20;   // 2 Mo
static int s_video = -1;
static OrbisKernelEqueue s_evenements;
static int64_t s_dernierFlip = 0;                   // numéro du dernier flip demandé
static int64_t s_montreePar[ECRAN_IMAGES] = {};     // flip qui a mis chaque image à l'écran (0 : jamais)
static uint32_t s_suivante = 0;
static PFN_vkQueueWaitIdle s_attendreFile;

static int64_t flipAffiche() {
    OrbisVideoOutFlipStatus st = {};
    if (sceVideoOutGetFlipStatus(s_video, &st) < 0) return s_dernierFlip;   // inconnu : ne pas bloquer
    return st.flipArg;
}

bool ecranOuvrir(VkInstance inst, PFN_vkGetInstanceProcAddr gipa, VkPhysicalDevice pd, VkDevice dev,
                 EcranPS4 *e, void (*journal)(const char *, ...)) {
#define DIRE(...) do { if (journal) journal(__VA_ARGS__); } while (0)
    auto gdpa = (PFN_vkGetDeviceProcAddr)gipa(inst, "vkGetDeviceProcAddr");
    auto memProps = (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(inst, "vkGetPhysicalDeviceMemoryProperties");
    auto creerImage = (PFN_vkCreateImage)gdpa(dev, "vkCreateImage");
    auto besoins = (PFN_vkGetImageMemoryRequirements)gdpa(dev, "vkGetImageMemoryRequirements");
    auto allouer = (PFN_vkAllocateMemory)gdpa(dev, "vkAllocateMemory");
    auto projeter = (PFN_vkMapMemory)gdpa(dev, "vkMapMemory");
    auto lier = (PFN_vkBindImageMemory)gdpa(dev, "vkBindImageMemory");
    auto disposition = (PFN_vkGetImageSubresourceLayout)gdpa(dev, "vkGetImageSubresourceLayout");
    s_attendreFile = (PFN_vkQueueWaitIdle)gdpa(dev, "vkQueueWaitIdle");
    if (!gdpa || !memProps || !creerImage || !besoins || !allouer || !projeter || !lier || !disposition || !s_attendreFile) {
        DIRE("ecran : fonctions Vulkan absentes"); return false;
    }

    s_video = sceVideoOutOpen(0xFF, 0, 0, nullptr);
    if (s_video < 0) { DIRE("ecran : sceVideoOutOpen %x", (unsigned)s_video); return false; }
    sceKernelCreateEqueue(&s_evenements, "ecran");
    sceVideoOutAddFlipEvent(s_evenements, s_video, nullptr);

    e->format = VK_FORMAT_B8G8R8A8_UNORM;
    e->taille = {1920, 1080};
    e->hertz = 60.0;
    VkPhysicalDeviceMemoryProperties mp; memProps(pd, &mp);
    const VkMemoryPropertyFlags voulu = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                        VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    void *adresses[ECRAN_IMAGES];
    uint32_t pasLigne = e->taille.width;   // en pixels
    for (int i = 0; i < ECRAN_IMAGES; i++) {
        VkImageCreateInfo ici = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici.imageType = VK_IMAGE_TYPE_2D; ici.format = e->format; ici.extent = {e->taille.width, e->taille.height, 1};
        ici.mipLevels = 1; ici.arrayLayers = 1; ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_LINEAR; ici.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (creerImage(dev, &ici, nullptr, &e->image[i]) != VK_SUCCESS) { DIRE("ecran : image %d", i); return false; }
        VkMemoryRequirements mr; besoins(dev, e->image[i], &mr);
        uint32_t type = UINT32_MAX;
        for (uint32_t t = 0; t < mp.memoryTypeCount && type == UINT32_MAX; t++)
            if ((mr.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & voulu) == voulu) type = t;
        if (type == UINT32_MAX) { DIRE("ecran : pas de memoire visible"); return false; }
        // un peu plus grand, pour pouvoir placer l'image sur une frontière de 2 Mo
        VkMemoryAllocateInfo mai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, mr.size + ALIGNEMENT_ECRAN, type};
        VkDeviceMemory mem;
        if (allouer(dev, &mai, nullptr, &mem) != VK_SUCCESS) { DIRE("ecran : allocation %d", i); return false; }
        uint8_t *p = nullptr;
        if (projeter(dev, mem, 0, VK_WHOLE_SIZE, 0, (void **)&p) != VK_SUCCESS) { DIRE("ecran : projection %d", i); return false; }
        uintptr_t a = (uintptr_t)p;
        VkDeviceSize decalage = ((a + ALIGNEMENT_ECRAN - 1) & ~(uintptr_t)(ALIGNEMENT_ECRAN - 1)) - a;
        if (mr.alignment > 1) decalage = (decalage + mr.alignment - 1) / mr.alignment * mr.alignment;
        if (lier(dev, e->image[i], mem, decalage) != VK_SUCCESS) { DIRE("ecran : liaison %d", i); return false; }
        VkImageSubresource sr = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
        VkSubresourceLayout sl; disposition(dev, e->image[i], &sr, &sl);
        adresses[i] = p + decalage + sl.offset;
        pasLigne = (uint32_t)(sl.rowPitch / 4);
    }
    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8R8G8B8_SRGB, ORBIS_VIDEO_OUT_TILING_MODE_LINEAR, 0,
                                  e->taille.width, e->taille.height, pasLigne);
    int r = sceVideoOutRegisterBuffers(s_video, 0, adresses, ECRAN_IMAGES, &attr);
    if (r < 0) { DIRE("ecran : sceVideoOutRegisterBuffers %x", (unsigned)r); return false; }
    DIRE("ecran : %u images %ux%u donnees a VideoOut (pas %u)", ECRAN_IMAGES, e->taille.width, e->taille.height, pasLigne);
    return true;
#undef DIRE
}

uint32_t ecranProchaine() {
    uint32_t i = s_suivante;
    // l'image i a été montrée par le flip n : elle quitte l'écran quand le flip n+1 est affiché
    if (s_montreePar[i])
        for (int essais = 0; flipAffiche() < s_montreePar[i] + 1 && essais < 200; essais++) {   // 1 s au plus
            OrbisKernelEvent ev; int n = 0; OrbisKernelUseconds attente = 5000;
            sceKernelWaitEqueue(s_evenements, &ev, 1, &n, &attente);
        }
    s_suivante = (i + 1) % ECRAN_IMAGES;
    return i;
}

bool ecranMontrer(uint32_t image, VkQueue file) {
    int64_t n = ++s_dernierFlip;
    int r = ac_ps4_submit_flip(s_video, image, ORBIS_VIDEO_OUT_FLIP_VSYNC, n);
    if (r != 0) {   // pas de flip par la puce : on attend qu'elle ait fini, puis flip par le processeur
        s_attendreFile(file);
        r = sceVideoOutSubmitFlip(s_video, (int)image, ORBIS_VIDEO_OUT_FLIP_VSYNC, n);
    }
    if (r < 0) return false;
    s_montreePar[image] = n;
    return true;
}
