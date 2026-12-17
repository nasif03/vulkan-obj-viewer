@echo off
slangc shaders\shader.slang -target spirv -entry vmain -stage vertex -o shaders/vert.spv
slangc shaders\shader.slang -target spirv -entry fmain -stage fragment -o shaders/frag.spv