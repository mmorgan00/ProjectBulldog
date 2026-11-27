# Project Bulldog

### Prerequisites

There are a few things you'll need pre-installed for now. Additionally, a GPU that supports Vulkan at least 1.3 as the engine uses dynamic rendering instead of render passes

- [Slang](https://github.com/shader-slang/slang/releases/)
- [VulkanSDK](https://vulkan.lunarg.com/sdk/home)

### Overview

- The current project is broken up into 3 main parts

1. third_party directory
   - This contains all third party libraries that are included or built from source. At time of writing this is:
     - fastgltf -> gltf loading
     - fmt -> string formatting, used for logginng
     - glm -> math library, rendering usages
     - imgui -> Dear IMGUI debug window library
     - nlohmann -> JSON parsing
     - SDL -> handles windowing and input handling. Will use audio features down the road
     - stb_image -> image loading
     - vkbootstrap -> helper library for initializing vulkan
     - volk -> vulkan helper library
   - Vulkan, notably, is not listed here, as the Vulkan SDK/drivers must be installed in the system. This is hopefully something I will include already in any prebuilt binaries I produce
2. orion directory
   - This contains the source code for the underlying engine.
   - The center of this is an entry.h file, which for now, defines the following:

   ```cpp
   extern void OE_init();

   extern void OE_update(float delta_time);

   ```

   Program execution then follows:

   ```cpp
   int main(){
   ...
   OE_init();
   ...
   // main loop
   OE_update(delta_time);
   ...
   }
   ```

   - Rather than hardcoding a execution flow, the goal is a config/data driven execution and an inversion of control
   - Scenes, assets, textures/materials and so on will be defined outside of the program and loaded at runtime to dictate execution

3. Sandbox
   - This contains the demo project I will use as a testbed for new features.
   - **Updated 26/11/26** As of commit 5ef49c760b92da4121970eaf024bdf444ae6cce8, the sandbox actually has the first iteration of "scenes". This is incredibly primitive right now, but bones are there and for the moment I'm happy with it.
   - Containsthe first implementation of my custom scripting Scheme. We'll see if this lasts or I drop it and just ship a Lua integration later. Speakinng of...


### Scripting 

- Scripting is handled through a custom Scheme. Practically this looks like Lisp but nothing you expect to work as far as function ccalls exists. 
- Under the hood, the script gets parsed into tokens and an evaluation tree when the script is loaded. I don't believe this falls into "interpreted" and instead is a little closer to a byte-code of sorts. 
- Variable support doesn't exist yet, some 'proper names' do (`delta_time`, `elapsed_time`, `self`) but calling those variables feels like a stretch. Given all of this is running through a custom VM in the engine or sorts, this will all be feature work added later.
- I'm not yet certain of exactly why I opted for this, my opening line is "because it sounded fun and it would teach me something", which it has been so far,  but I'm also trying to claim that someday this will become an actual game, and not just a tech demo, and this is not the most productive approach I could've taken. Anyways, you can make some cubes move without writing C++ code today, and that would get me a good chunk of the way towards a really bad mario clone, and I've had fun with it so far.  



### Renderer overview

- The Renderer is split up into a 'frontend' and 'backend'.
- Renderer Backends I am calling Render Engines
- The point of this separation is so that down the road I can implement other graphics APIs beyond Vulkan and not have to redo the entire wiring of object updating to draw calls, or if I decide to shift to a deffered renderer or a GPU driven renderer, the API to the rest of the code can stay mostly intact
- The API for the frontend is pretty straightforward

```cpp
## orion/core/renderer.h
class Renderer {
  void init(app_state& state);
  void cleanup();
  void draw();
  std::shared_ptr<RenderComponent> loadScene(std::string_view fileName);
  void resize_window();
  void set_camera(Camera* camera);
```

- Init/shutdown functions, draw the next frame, set a camera to use as the view matrix, and handle window resizes make up the 'core' functions
- loadScene is the first 'real' API of the engine in my opinion. This takes in a file path which, as of now, must be realtive to the assets folder from the executable. - Note: This needs improving. Relative paths like that are annoying to deal with, and it should be doing some sort of copying, or path handling on it's own, or any number of things - loadScene currently only supports a GLTF Binary file (GLB). You can see an example below
  ![Station Render example](screenshots/Station-Render.png "Station GLB Render")
  > Screenshot captured in-engine
- Currently, a compute shader execution to set a background is supported, and a simple PBR-ish shader in a  forward graphics pipeline
- Proper named `RenderPasses` in vulkan are not used. As of Vulkan 1.3, dynamic rendering is supported, which is what I am using
  - Current draw process psuedo code is as follows:

  ```
  run(){
  gameDefinedTick();
  engineUpdate(); // Physics updates, input handling, etc.

  // Render specific steps

  drawImage = allocateImage(); // An image is requested from the swapchain to support better draw resolution. This will be transitioned into the required formats for each draw step
  transitionImage(drawImage); // Transition for drawing into
  runComputeBackground(drawImage); // Compute background is first drawn
  for(object in drawableObjects) {  // Objects are sorted based on required pipelines to optimizing un-neccessary rebinds of pipelines
      objectDraw(drawImage);
  }
  transitionImage(drawImage); // Transition for presenting
  copyImage(drawImage, presentImage);
  swapchainPresentImage(presentImage);
  }
  ```

  - I do not declare a dedicated 'RenderPass' and instead use my own image to draw into along the way. This will help down the road for better postprocess effects.

#### Utils

- Logging macro OE_LOG

  ```cpp
  // First declare a log group
  DECLARE_LOG_CATEGORY(DEMO_CATEGORY)
  // Using the log macro
  OE_LOG(LOG_GROUP, SEVERITY, "format string {}", "format string arg");
  ```

  - It uses fmt under the hood for fstring, so use {} as the identifier. This should raise compiler errors if improperly formatted as such
  - By default, TRACE severity logs are not output. This means by default, any trace logs used in engine intialization will not be produced. I believe this is fine, and they can be turned on for finer debugging.
  - It can be changed by modifying this line in orion/util/logger.hpp:
    ```cpp
    Logger() : minVerbosity_(LOG_LEVEL::INFO) {}
    ```
    however I am intending to move this to configuration file rather than needing to recompile a header
  - Alternatively, you can call this:

  ```cpp
  Logger::Get().SetMinVerbosity(LOG_LEVEL verbosity);
  ```

### Feature roadmap

- [x] Build system revamp
- [x] scene graph declaration - initial impl working, will be continually revisited
  - Further progress will have object, mesh files, script referencing, materials, and so on, that is assembled into a scene graph
  - **Updated 26/11/26** As of commit 5ef49c760b92da4121970eaf024bdf444ae6cce8, there is now very minimal scene file support. Calling it a "graph" would be like calling my coffee cup the holy grail, but the example in /sandbox/assets/scenes/demo.oes show cases what works for now
- [X] ECS system - more to come, base impl and integration complete.
  - First pass of ECS usage is in and is mostly working. Instead of Flecs, Entt is hooked up and supports a Rendering component, a Transform Component, and a Script component. 
  - I have found I have less of an appetite for deeply nested OOP hierarchies. 
- [ ] Physics system (targeted to use Jolt)
  - At minimum, giving actors the ability to move around and a basic collision system.
- [ ] Audio
- [x] PBR Material support
  - Basic PBR rendering according to gltf file spec is supported
- [ ] Rendering improvements (in progress)
  - This will likely be a continual area of focus, however for now we have GLTF loading/rendering and very basic lighting. This should carry for a good amount of time while other features are implemented
  - More lights
- [ ] Multi-API graphics
  - Vulkan was the first choice as a) I develop on linux and b) it's cross platform already to my other windows machine
    - As of [9c1d1ad](https://github.com/mmorgan00/ProjectBulldog/commit/9c1d1ade00d5fd01d00b8154a1914d967b91971d), render module supports a backend abstraction from rest of the app
    - Currently only supports Vulkan, however has the foundation to support other APIs.
  - [ ] DirectX
  - [ ] OpenGL -> for if I want to support older devices that don't support vulkan 1.3
  - [ ] Metal -> Apple support is something I would like to do at some point, but is not a priority

### Current development focus:
 1. Deferred Rendering core loop
 2. SSAO post-process, to take advantage of the G Buffer implementation from defferred
 3. Libraries for 'other engine func' (flecs for ECS, Jolt for physics is the thought).

### Building and running the demo

- My current build process relies on CMake

#### Linux

```bash
# Clone repo
git clone git@github.com:mmorgan00/ProjectBulldog.git
cd ProjectBulldog
# Build
cmake -S ./ -B ./build
cd build
cmake --build .
# Execute Demo program
./orion/demo
```

#### Windows

- Coming soon

#### Mac

- A very long way down the road. At some point I'll investigate, but this is not something I anticipate happening for a while


### Regarding AI

AI in game development is still polarizing as of writing this (11/21/26). I didn't feel the need to clarify as I felt the breadcrumbs I have of surely-awful code in some spots and updating this section in my README while scrolling past the engine API section for the entrypoint that I know is out of date, or the roadmap section I've since replaced with my Issues page might convince you.

However, [the Big Walk event](https://kotaku.com/house-igf-awards-big-walk-gen-ai-llm-untitled-goose-game-2000755488) (this is not an endorsement of kotaku) made me feel I had to spell it out explicitly.

So, here is my disclaimer on how AI has and will be used on this project.

1. **All code as you see it today was entered into my editor by me.**

I do not use claude code or copilot or other agentic coding tools. I use [Doom Emacs](https://github.com/doomemacs/core) as my editor, and some day will link my dotfiles.
    
That said...

2. **I cannot guarantee all of the code you see was not 'touched' by AI in some way.**

I have had bugs, I have had code that didn't compile, I have not known how something worked. So, like someone who learned to code before ChatGPT or whatever the first one was launched, I googled what was wrong. What is contained in those search results, be it a stack overflow post or a blog detailing how to do something, I cannot guarantee how it was produced as that is out of my control. 


3. **Pipeline assets are to be human authored.**

I do not have any assets today. I have some basic shaders from the vulkan tutorial I was following, and a 'procedural' cube that spins as of today. When proper assets do come: my family and friends are convinced I have a hidden art skill I have not embraced, and so I owe it to them to at least try.
