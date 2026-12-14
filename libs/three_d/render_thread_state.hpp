#pragma once

#ifndef BLIT3D_RENDER_THREADS
#define BLIT3D_RENDER_THREADS 1
#endif

#if BLIT3D_RENDER_THREADS > 1
#define BLIT3D_RENDER_LOCAL thread_local
#else
#define BLIT3D_RENDER_LOCAL
#endif
