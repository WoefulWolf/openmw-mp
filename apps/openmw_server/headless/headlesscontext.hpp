#ifndef OPENMW_SERVER_HEADLESS_HEADLESSCONTEXT_H
#define OPENMW_SERVER_HEADLESS_HEADLESSCONTEXT_H

#include <osg/ref_ptr>

struct SDL_Window;

namespace osgViewer
{
    class Viewer;
}

namespace SDLUtil
{
    class GraphicsWindowSDL2;
}

namespace OMWServer
{
    /// A hidden window with a GL context that is never drawn to; loading the scene graph queries
    /// GL features. On Linux with no display, use SDL_VIDEODRIVER=offscreen.
    class HeadlessContext
    {
    public:
        HeadlessContext();
        ~HeadlessContext();

        HeadlessContext(const HeadlessContext&) = delete;
        HeadlessContext& operator=(const HeadlessContext&) = delete;

        /// Realizing records the GL extensions and formats the scene code reads
        void attach(osgViewer::Viewer& viewer);

        /// Call every tick: Windows treats a window that stops answering messages as frozen
        void pumpEvents();

    private:
        SDL_Window* mWindow = nullptr;
        osg::ref_ptr<SDLUtil::GraphicsWindowSDL2> mGraphicsWindow;
    };
}

#endif
