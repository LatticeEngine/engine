#include "Vulkan/Surface.h"

#include "Logging/Logger.h"

namespace lattice::vulkan {
	std::unique_ptr<Surface> Surface::create(const Instance& instance, const PhysicalDevice& card, HWND window)
	{
		std::unique_ptr<Surface> surface(new Surface());
		surface->_functions = instance.functions();
		surface->_instance = instance.handle();

		VkWin32SurfaceCreateInfoKHR info{ VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
		info.hinstance = GetModuleHandleW(nullptr);	// our program
		info.hwnd = window;

		const VkResult result = surface->_functions.vkCreateWin32SurfaceKHR(surface->_instance, &info, nullptr, &surface->_surface);
		if (result != VK_SUCCESS) 
		{
			LATTICE_LOG_ERROR(Renderer, "Could not create the Vulkan surface of the window (VkResult {})", static_cast<int>(result));
			return nullptr;
		}

		// A card can draw without being able to show it in this window: the screen may be plugged into another one.
		VkBool32 canPresent = VK_FALSE;
		const VkResult asked = surface->_functions.vkGetPhysicalDeviceSurfaceSupportKHR(card.handle, card.families.graphics, surface->_surface, &canPresent);
		if (asked != VK_SUCCESS || !canPresent) 
		{
			LATTICE_LOG_ERROR(Renderer, "{} cannot show images in this window (VkResult {})", card.name, static_cast<int>(asked));
			return nullptr;	// the destructor of surface destroys what was created
		}

		return surface;
	}

	Surface::~Surface()
	{
		if (_surface != VK_NULL_HANDLE) 
		{
			_functions.vkDestroySurfaceKHR(_instance, _surface, nullptr);
		}
	}
}