#include "headlesscontext.hpp"

#include <stdexcept>
#include <string>

#include <SDL.h>

#include <osg/GL>

#include <osgViewer/Viewer>

#include <components/debug/debuglog.hpp>
#include <components/sceneutil/color.hpp>
#include <components/sceneutil/depth.hpp>
#include <components/sceneutil/glextensions.hpp>
#include <components/sceneutil/util.hpp>
#include <components/sdlutil/sdlgraphicswindow.hpp>

namespace OMWServer
{
    namespace
    {
        constexpr int contextSize = 1;

        // Runs while the context is current during realize.
        class LogRendererOperation : public osg::GraphicsOperation
        {
        public:
            LogRendererOperation()
                : GraphicsOperation("LogRendererOperation", false)
            {
            }

            void operator()(osg::GraphicsContext*) override
            {
                const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
                Log(Debug::Info) << "Headless GL context: " << (renderer != nullptr ? renderer : "unknown");
            }
        };
    }

    HeadlessContext::HeadlessContext()
    {
        // Handle Ctrl+C ourselves; SDL would turn it into SDL_QUIT
        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        if (SDL_WasInit(SDL_INIT_VIDEO) == 0)
        {
            SDL_SetMainReady();
            if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_NOPARACHUTE) != 0)
                throw std::runtime_error("Could not initialize SDL video: " + std::string(SDL_GetError()));
        }

        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

        mWindow = SDL_CreateWindow("openmw-server", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, contextSize,
            contextSize, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS | SDL_WINDOW_SKIP_TASKBAR);
        if (mWindow == nullptr)
            throw std::runtime_error("Could not create the headless GL context: " + std::string(SDL_GetError()));

        osg::ref_ptr<osg::GraphicsContext::Traits> traits = new osg::GraphicsContext::Traits;
        traits->x = 0;
        traits->y = 0;
        SDL_GL_GetDrawableSize(mWindow, &traits->width, &traits->height);
        traits->windowName = "openmw-server";
        traits->windowDecoration = false;
        traits->vsync = 0;
        traits->inheritedWindowData = new SDLUtil::GraphicsWindowSDL2::WindowData(mWindow);

        mGraphicsWindow = new SDLUtil::GraphicsWindowSDL2(traits, SDLUtil::VSyncMode::Disabled);
        if (!mGraphicsWindow->valid())
            throw std::runtime_error("Could not create the headless graphics context");
    }

    HeadlessContext::~HeadlessContext()
    {
        if (mGraphicsWindow)
            mGraphicsWindow->closeImplementation();
        mGraphicsWindow = nullptr;
        if (mWindow != nullptr)
            SDL_DestroyWindow(mWindow);
    }

    bool HeadlessContext::pumpEvents()
    {
        bool quit = false;
        SDL_Event event;
        while (SDL_PollEvent(&event) != 0)
        {
            if (event.type == SDL_QUIT)
                quit = true;
        }
        return quit;
    }

    void HeadlessContext::attach(osgViewer::Viewer& viewer)
    {
        // The context exists only to be queried
        viewer.setThreadingModel(osgViewer::ViewerBase::SingleThreaded);

        osg::Camera* camera = viewer.getCamera();
        camera->setGraphicsContext(mGraphicsWindow);
        camera->setViewport(0, 0, mGraphicsWindow->getTraits()->width, mGraphicsWindow->getTraits()->height);

        osg::ref_ptr<SceneUtil::OperationSequence> realizeOperations = new SceneUtil::OperationSequence(false);
        realizeOperations->add(new LogRendererOperation());
        realizeOperations->add(new SceneUtil::GetGLExtensionsOperation());
        realizeOperations->add(new SceneUtil::SelectDepthFormatOperation());
        realizeOperations->add(new SceneUtil::Color::SelectColorFormatOperation());
        viewer.setRealizeOperation(realizeOperations);
        viewer.realize();
        // GraphicsWindowSDL2 shows the window on realize
        SDL_HideWindow(mWindow);

        if (!SceneUtil::glExtensionsReady())
            throw std::runtime_error("The headless GL context did not report its extensions");
    }
}
