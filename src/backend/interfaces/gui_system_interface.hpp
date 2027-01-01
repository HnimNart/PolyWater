#pragma once

#include <functional>
#include <memory>
#include <string>

#include "app_info.hpp"
#include "core/types.hpp"

namespace app
{

class IGUISystem
{
public:
  virtual ~IGUISystem() = default;

  // Context lifecycle
  virtual void init(const ApplicationCreateInfo& info) = 0;
  virtual void deinit() = 0;

  // Frame lifecycle
  virtual void beginFrame() = 0;
  virtual void endFrame() = 0;
  virtual void render() = 0;

  virtual bool getWindowSize(const std::string& windowName,
                             WindowSize& size) = 0;
  virtual void setWindowSize(const WindowSize& size) = 0;

  // Calls drawMenus inside the main menu bar, if it is visible
  virtual void renderMenu(const std::function<void()>& drawMenus) = 0;

  // Settings/Config
  virtual void setConfigFlags(unsigned int flags) = 0;
  virtual void loadSettings(const char* filename) = 0;
  virtual void saveSettings(const char* filename) = 0;

  // Called by the backend when the display DPI scale changes.
  // @param scaleRatio  new_scale / old_scale (multiply existing font scale by this)
  virtual void onDpiScaleChanged(float /*scaleRatio*/) {}
};

using IGUISystemPtr = std::shared_ptr<IGUISystem>;

}  // namespace app
