@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat"

set LIBS=dep/glfw/lib-vc2026/glfw3dll.lib opengl32.lib gdi32.lib user32.lib shell32.lib %VULKAN_SDK%\Lib\vulkan-1.lib
set INCLUDES=/I"include" /I"dep/glfw/include" /I"%VULKAN_SDK%\Include" /I"dep/imgui/" /I"dep/imgui/backends"
set OUTPUT=bin/voxeled.exe
set IMGUI=imgui imgui_draw imgui_tables imgui_widgets
set IMGUI_BACKENDS=imgui_impl_glfw imgui_impl_vulkan
set OBJ=obj/main.obj obj/imgui.obj obj/imgui_draw.obj obj/imgui_tables.obj obj/imgui_widgets.obj obj/imgui_impl_glfw.obj obj/imgui_impl_vulkan.obj

if not exist "obj" mkdir "obj"
if not exist "bin" mkdir "bin"

cl /c /EHsc /std:c++20 src/main.cpp %INCLUDES% /Fo:obj/main.obj

for %%f in (%IMGUI%) do (
	if not exist obj/%%f.obj (
		cl /c /EHsc /std:c++20 dep/imgui/%%f.cpp %INCLUDES% /Fo:obj/%%f.obj
	)	
)

for %%f in (%IMGUI_BACKENDS%) do (
	if not exist obj/%%f.obj (
		cl /c /EHsc /std:c++20 dep/imgui/backends/%%f.cpp %INCLUDES% /Fo:obj/%%f.obj
	)	
)

link %OBJ% %LIBS% /OUT:bin/main.exe

endlocal