// Écran de la PS4 pour une appli Vulkan (Mesa RADV de Crema) : trois images 1920x1080 en mémoire
// visible par le processeur, données à VideoOut, et un « flip » mis en file derrière le travail de la puce.
// Pas de VK_KHR_swapchain : l'appli dessine directement dans ces images.
// Licence MIT (voir LICENSE-MIT).
#pragma once
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan_core.h>

#define ECRAN_IMAGES 3

struct EcranPS4 {
    VkImage image[ECRAN_IMAGES];
    VkFormat format;          // VK_FORMAT_B8G8R8A8_UNORM
    VkExtent2D taille;        // 1920x1080
    double hertz;             // 60
};

// Ouvre VideoOut et prépare les images. journal : fonction printf de l'appli (peut être NULL).
bool ecranOuvrir(VkInstance inst, PFN_vkGetInstanceProcAddr gipa, VkPhysicalDevice pd, VkDevice dev,
                 EcranPS4 *e, void (*journal)(const char *, ...));
// Numéro de la prochaine image où dessiner ; attend qu'elle ne soit plus à l'écran.
uint32_t ecranProchaine();
// Montre l'image : le flip part quand la puce a fini ce qui a déjà été envoyé (vkQueueSubmit) sur la file.
// file : la file Vulkan utilisée (secours : attente de la puce puis flip par le processeur).
bool ecranMontrer(uint32_t image, VkQueue file);
