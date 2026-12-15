---@meta

--- widget API
---@class widget
widget = {}

--- Plays a sound. ---
---@param audio string
---@param loops? number
---@param volume? number
---@return userdata
function widget.playSound(audio, loops, volume) end

--- Returns the position of a widget. ---
---@param widgetName string
---@return Vec2I
function widget.getPosition(widgetName) end

--- Sets the position of a widget. ---
---@param widgetName string
---@param position Vec2I
function widget.setPosition(widgetName, position) end

--- Returns the size of a widget. ---
---@param widgetName string
---@return Vec2I
function widget.getSize(widgetName) end

--- Sets the size of a widget. ---
---@param widgetName string
---@param size Vec2I
function widget.setSize(widgetName, size) end

--- Sets the visibility of a widget. ---
---@param widgetName string
---@param visible boolean
function widget.setVisible(widgetName, visible) end

--- Returns whether the widget is visible. ---
---@param widgetName string
---@return boolean?
function widget.active(widgetName) end

--- Sets focus on the specified widget. ---
---@param widgetName string
function widget.focus(widgetName) end

--- Returns whether the specified widget is currently focused. ---
---@param widgetName string
---@return boolean?
function widget.hasFocus(widgetName) end

--- Unsets focus on the specified focused widget. ---
---@param widgetName string
function widget.blur(widgetName) end

--- Returns the arbitrary data value set for the widget. ---
---@param widgetName string
---@return Json
function widget.getData(widgetName) end

--- Sets arbitrary data for the widget. ---
---@param widgetName string
---@param data Json
function widget.setData(widgetName, data) end

--- Returns the full name for any widget at screenPosition. ---
---@param screenPosition Vec2I
---@return string
function widget.getChildAt(screenPosition) end

--- Returns whether the widget contains the specified screenPosition. ---
---@param widgetName string
---@param screenPosition Vec2I
---@return boolean
function widget.inMember(widgetName, screenPosition) end

--- Creates a new child widget with the specified config and adds it to the specified widget, optionally with the specified name. ---
---@param widgetName string
---@param childConfig Json
---@param childName string
function widget.addChild(widgetName, childConfig, childName) end

--- Removes all child widgets of the specified widget. ---
---@param widgetName string
function widget.removeAllChildren(widgetName) end

--- Removes the specified child widget from the specified widget. --- ## Widget specific callbacks These callbacks only work for some widget types. ---
---@param widgetName string
---@param childName string
function widget.removeChild(widgetName, childName) end

--- Returns the text set in a TextBoxWidget. ---
---@param widgetName string
---@return string
function widget.getText(widgetName) end

--- Sets the text of: LabelWidget, ButtonWidget, TextBoxWidget ---
---@param widgetName string
---@param text string
function widget.setText(widgetName, text) end

--- Sets the font color of: LabelWidget, ButtonWidget, TextBoxWidget ---
---@param widgetName string
---@param color Color
---@param alpha? number Optional native float alpha override, clamped to [0,1].
function widget.setFontColor(widgetName, color, alpha) end

--- Sets the image of an ImageWidget. ---
---@param widgetName string
---@param imagePath string
function widget.setImage(widgetName, imagePath) end

--- Sets the scale of an ImageWidget. ---
---@param widgetName string
---@param imageScale number
function widget.setImageScale(widgetName, imageScale) end

--- Sets the rotation of an ImageWidget. ---
---@param widgetName string
---@param imageRotation number
function widget.setImageRotation(widgetName, imageRotation) end

--- Sets whether the ButtonWidget should be enabled. ---
---@param widgetName string
---@param enabled boolean
function widget.setButtonEnabled(widgetName, enabled) end

--- Sets the baseImage of a ButtonWidget. ---
---@param widgetName string
---@param baseImage string
function widget.setButtonImage(widgetName, baseImage) end

--- Sets the full image set of a ButtonWidget. ``` { base = "image.png", hover = "image.png", pressed = "image.png", disabled = "image.png", } ``` ---
---@param widgetName string
---@param imageSet Json
function widget.setButtonImages(widgetName, imageSet) end

--- Similar to widget.setButtonImages, but sets the images used for the checked state of a checkable ButtonWidget. ---
---@param widgetName string
---@param imageSet Json
function widget.setButtonCheckedImages(widgetName, imageSet) end

--- Sets the overlay image of a ButtonWidget. ---
---@param widgetName string
---@param overlayImage string
function widget.setButtonOverlayImage(widgetName, overlayImage) end

--- Returns whether the ButtonWidget is checked. ---
---@param widgetName string
---@return boolean
function widget.getChecked(widgetName) end

--- Sets whether a ButtonWidget is checked ---
---@param widgetName string
---@param checked boolean
function widget.setChecked(widgetName, checked) end

--- Returns the index of the selected option in a ButtonGroupWidget. ---
---@param widgetName string
---@return number
function widget.getSelectedOption(widgetName) end

--- Returns the data of the selected option in a ButtonGroupWidget. Nil if no option is selected. ---
---@param widgetName string
---@return Json
function widget.getSelectedData(widgetName) end

--- Sets the selected option index of a ButtonGroupWidget. ---
---@param widgetName string
---@param index number
function widget.setSelectedOption(widgetName, index) end

--- Sets whether a ButtonGroupWidget option should be enabled. ---
---@param widgetName string
---@param index number
---@param enabled boolean
function widget.setOptionEnabled(widgetName, index, enabled) end

--- Sets whether a ButtonGroupWidget option should be visible. ---
---@param widgetName string
---@param index number
function widget.setOptionVisible(widgetName, index) end

--- Sets the progress of a ProgressWidget. Value should be between 0.0 and 1.0. ---
---@param widgetName string
---@param value number
function widget.setProgress(widgetName, value) end

--- Sets whether the SliderBarWidget should be enabled. ---
---@param widgetName string
---@param enabled boolean
function widget.setSliderEnabled(widgetName, enabled) end

--- Gets the current value of a SliderBarWidget. ---
---@param widgetName string
---@return integer?
function widget.getSliderValue(widgetName) end

--- Sets the current value of a SliderBarWidget. ---
---@param widgetName string
---@param newValue integer
function widget.setSliderValue(widgetName, newValue) end

--- Sets the minimum, maximum and (optionally) delta values of a SliderBarWidget. ---
---@param widgetName string
---@param newMin integer
---@param newMax integer
---@param newDelta? integer
function widget.setSliderRange(widgetName, newMin, newMax, newDelta) end

--- Clears all items in a ListWidget. ---
---@param widgetName string
function widget.clearListItems(widgetName) end

--- Adds a list item to a ListWidget using the configured template, and returns the name of the added list item. ---
---@param widgetName string
---@return string
function widget.addListItem(widgetName) end

--- Removes a list item from a ListWidget at a specific index. ---
---@param widgetName string
---@param at size_t
function widget.removeListItem(widgetName, at) end

--- Returns the name of the currently selected widget in a ListWidget. ---
---@param widgetName string
---@return string
function widget.getListSelected(widgetName) end

--- Sets the selected widget of a ListWidget. ---
---@param widgetName string
---@param selected string
function widget.setListSelected(widgetName, selected) end

--- Registers a member callback for a ListWidget's list items to use. ---
---@param widgetName string
---@param callbackName string
---@param callback LuaFunction
function widget.registerMemberCallback(widgetName, callbackName, callback) end

--- Returns the full item bag contents of an ItemGridWidget. ---
---@param widgetName string
---@return Json
function widget.itemGridItems(widgetName) end

--- Returns the descriptor of the item in the specified item slot widget. ---
---@param widgetName string
---@return ItemDescriptor
function widget.itemSlotItem(widgetName) end

--- Sets the item in the specified item slot widget. ---
---@param widgetName string
---@param itemDescriptor Json
function widget.setItemSlotItem(widgetName, itemDescriptor) end

--- Sets the progress overlay on the item slot to the specified value (between 0 and 1). ---
---@param widgetName string
---@param progress number
function widget.setItemSlotProgress(widgetName, progress) end

--- Binds the canvas widget with the specified name as userdata for easy access. The `CanvasWidget` has the following methods:
---@param widgetName string
---@return CanvasWidget
function widget.bindCanvas(widgetName) end


--- Returns the current scroll offset of a ScrollArea widget, or nil if it is not a ScrollArea.
---@param widgetName string
---@return Vec2I?
function widget.getScrollOffset(widgetName) end

--- Sets the scroll offset of a ScrollArea widget. ---
---@param widgetName string
---@param offset Vec2I
function widget.setScrollOffset(widgetName, offset) end

--- Returns the maximum scroll position of a ScrollArea widget. ---
---@param widgetName string
---@return Vec2I
function widget.getMaxScrollPosition(widgetName) end
