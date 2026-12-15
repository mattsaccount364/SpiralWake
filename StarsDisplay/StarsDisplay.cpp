// StarsDisplay.cpp : Defines the entry point for the application.
//

#include "stdafx.h"
#include <stdio.h>
#include <GL/gl.h>			/* OpenGL header file */
#include <GL/glu.h>			/* OpenGL utilities header file */

float *gX = NULL, *gY = NULL;

int g_NumVertices;
FILE *g_InputFile  = NULL;
HDC gHDC;
HGLRC ghRC;

bool InitOpenGL (HWND hWnd);
void Cleanup (HWND hWnd);
void glResetViewDim (int width, int height);

bool Render (HWND hWnd);
bool ReadData (void);

bool InitOpenGL (HWND hWnd)
{ // Initialize memory for the vertices
  g_InputFile = fopen ("output.dat", "rb+");
  if (g_InputFile != NULL)
  { fread (&g_NumVertices, sizeof (int), 1, g_InputFile);
    gX = new float[g_NumVertices];
    gY = new float[g_NumVertices];
  }
  else
  { return false; }

  HDC hDC = GetDC (hWnd);
  PIXELFORMATDESCRIPTOR pfd;
  int pf;

  /* there is no guarantee that the contents of the stack that become
     the pfd are zeroed, therefore _make sure_ to clear these bits. */
  memset (&pfd, 0, sizeof(pfd));
  pfd.nSize        = sizeof(pfd);
  pfd.nVersion     = 1;
  pfd.dwFlags      = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
  pfd.iPixelType   = PFD_TYPE_RGBA;
  pfd.cColorBits   = 32;

  pf = ChoosePixelFormat (hDC, &pfd);
  if (pf == 0)
  { MessageBox (NULL, "ChoosePixelFormat() failed: Cannot find a suitable pixel format.", "Error", MB_OK); 
	  return false;
  } 
 
  if (SetPixelFormat (hDC, pf, &pfd) == FALSE)
  { MessageBox(NULL, "SetPixelFormat() failed:  Cannot set format specified.", "Error", MB_OK);
	  return false;
  } 

  DescribePixelFormat (hDC, pf, sizeof (PIXELFORMATDESCRIPTOR), &pfd);

  ReleaseDC (hWnd, hDC);
  
  // More opengl initialization
  gHDC = GetDC (hWnd); // Grab on and don't let go until the program is done.
  ghRC = wglCreateContext (gHDC);
  wglMakeCurrent(gHDC, ghRC);
  
  RECT rt;
  GetClientRect (hWnd, &rt);
  glResetViewDim (rt.right, rt.bottom);

  return true;
}

void Cleanup (HWND hWnd)
{ // OpenGL de-initialization
  wglMakeCurrent (NULL, NULL);
  ReleaseDC (hWnd, gHDC);
  wglDeleteContext (ghRC);

  if (g_InputFile != NULL)
  { fclose (g_InputFile);
    g_InputFile = NULL;
  }
  
  if (gX != NULL)
  { delete [] gX; }
  if (gY != NULL)
  { delete [] gY; }
}

void glResetViewDim (int width, int height)
{ glViewport (0, 0, width, height);
  glMatrixMode (GL_PROJECTION);
  glLoadIdentity ();
  gluOrtho2D (0.0, width, 0.0, height);
  glMatrixMode (GL_MODELVIEW);
}

bool Render (HWND hWnd)
{ RECT rt;
  GetClientRect (hWnd, &rt);
  if (ReadData () == false)
  { return false; }

  glClear (GL_COLOR_BUFFER_BIT);

  glBegin (GL_POINTS);
  glColor3f (1.0, 1.0, 1.0);
  int i;
  for (i = 0; i < g_NumVertices; i++)
  { glVertex2i ((int) gX[i], rt.bottom - (int) gY[i]); }

  glEnd ();
  glFlush ();

  SwapBuffers (gHDC);

  return true;
}

bool ReadData (void)
{ /*for (i = 0; i < g_NumVertices; i++)
  { ElementsRead = 0;
    ElementsRead += fread (&x, sizeof (float), 1, g_InputFile);
    ElementsRead += fread (&y, sizeof (float), 1, g_InputFile);
    ElementsRead += fread (&z, sizeof (float), 1, g_InputFile);
    if (ElementsRead < 3)
    { return false; }

    g_Vertices[i].x = x;
    g_Vertices[i].y = y;
    g_Vertices[i].z = 1.0;
  }*/
  
  int ElementsRead = 0;
  ElementsRead += fread (gX, sizeof (float), g_NumVertices, g_InputFile);
  ElementsRead += fread (gY, sizeof (float), g_NumVertices, g_InputFile);
  
  if (ElementsRead < 2 * g_NumVertices)
  { return false; }

  return true;
}

LRESULT WINAPI MsgProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{ switch(msg)
  { case WM_DESTROY:
    { PostQuitMessage (0);
      return 0;
    }
    case WM_KEYDOWN:
    { PostQuitMessage (0);
      return 0;
    }
  }

  return DefWindowProc (hWnd, msg, wParam, lParam);
}

int __stdcall WinMain (HINSTANCE /*hInst*/, HINSTANCE, LPSTR, INT)
{ // Register the window class
  WNDCLASSEX wc = { sizeof(WNDCLASSEX), CS_CLASSDC, MsgProc, 0L, 0L,
                    GetModuleHandle (NULL), NULL, NULL, NULL, NULL,
                    "StarsDisplay", NULL };
  RegisterClassEx (&wc);

  // Create the application's window
  HWND hWnd = CreateWindow("StarsDisplay", "StarsDisplay",
                            WS_POPUP, 0, 0,
                            GetSystemMetrics (SM_CXSCREEN), GetSystemMetrics (SM_CYSCREEN),
                            GetDesktopWindow (), NULL, wc.hInstance, NULL);

  // Initialize
  if (InitOpenGL (hWnd) == false)
  { MessageBox (hWnd, "Failed to initialize.", "", MB_OK); }
  
  // Show the window
  ShowWindow (hWnd, SW_SHOWDEFAULT);
  UpdateWindow (hWnd);

  // Enter the message loop
  MSG msg;
  ZeroMemory (&msg, sizeof (msg));
  while (msg.message != WM_QUIT)
  { if (PeekMessage (&msg, NULL, 0U, 0U, PM_REMOVE))
    { TranslateMessage (&msg);
      DispatchMessage (&msg);
    }
    else
    { if (Render (hWnd) == false)
      { break; }
      Sleep (40);
    }                            
  }

  // Clean up everything and exit the app
  Cleanup (hWnd);
  UnregisterClass ("StarsDisplay", wc.hInstance);
  return 0;
}