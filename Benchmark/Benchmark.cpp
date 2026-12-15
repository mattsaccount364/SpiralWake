// Benchmark.cpp : Defines the entry point for the console application.
//

#include "stdafx.h"
#include <math.h>
#include <malloc.h>
#include <stdio.h>
#include <windows.h>
#include <conio.h>

void InitStars (void);
bool Execute32Alg1 (void);
bool Execute32Alg2 (void);

const int gNumStars = 1000;

float *Xf, *Yf, *dXf, *dYf, *massf;

int _tmain(int argc, _TCHAR* argv[])
{ Xf = (float *) _aligned_malloc (sizeof (float) * gNumStars, 16);
  Yf = (float *) _aligned_malloc (sizeof (float) * gNumStars, 16);
  dXf = (float *) _aligned_malloc (sizeof (float) * gNumStars, 16);
  dYf = (float *) _aligned_malloc (sizeof (float) * gNumStars, 16);
  massf = (float *) _aligned_malloc (sizeof (float) * gNumStars, 16);
  
  // Initialize data
  printf ("\r\n");
  InitStars ();

  LARGE_INTEGER li1a, li1b, li2a, li2b, freq;
  int i;
  const int numIters = 100;
  QueryPerformanceFrequency (&freq);

  // Benchmark algorithm 1
  QueryPerformanceCounter (&li1a);
  for (i = 0; i < numIters; i++)
  { if (Execute32Alg1 () == false)
    { break; }
  }
  QueryPerformanceCounter (&li1b);
  // End benchmark of algorithm 1

  // Initialize data
  printf ("\r\n");
  InitStars ();

  // Benchmark algorithm 2
  QueryPerformanceCounter (&li2a);
  for (i = 0; i < numIters; i++)
  { if (Execute32Alg2 () == false)
    { break; }
  }
  QueryPerformanceCounter (&li2b);
  // End benchmark of algorithm 2

  printf ("\r\n");

  // Results:
  double fps1, fps2, deltaT;

  deltaT = (double) ((double) li1b.QuadPart - (double) li1a.QuadPart) / (double) freq.QuadPart;
  fps1 = (double) i / deltaT;
  printf ("Algorithm 1: %d frames, %f seconds, %f fps\n", numIters, deltaT, fps1);
  
  deltaT = (double) ((double) li2b.QuadPart - (double) li2a.QuadPart) / (double) freq.QuadPart;
  fps2 = (double) i / deltaT;
  printf ("Algorithm 2: %d frames, %f seconds, %f fps\n", numIters, deltaT, fps2);
  
  printf ("Factor of improvement: %f / %f = %f\n", fps2, fps1, fps2 / fps1);
  
  getch ();
  
  _aligned_free (Xf);     Xf = NULL;
  _aligned_free (Yf);     Yf = NULL;
  _aligned_free (dXf);    dXf = NULL;
  _aligned_free (dYf);    dYf = NULL;
  _aligned_free (massf);  massf = NULL;
  
  return 0;
}

bool Execute32Alg1 (void)
{ float distance_squared;
  float distance;
  float deltaX, deltaY;
  float deltadX, deltadY;

  int i;
  int j;
  for (i = 0; i < gNumStars; i++)
  { for (j = i + 1; j < gNumStars; j++)
    { deltaX = Xf[i] - Xf[j];
      deltaY = Yf[i] - Yf[j];

      distance_squared = deltaX * deltaX + deltaY * deltaY;
      if (distance_squared <= 10.0f) // Prevent divide by 0, or stars approaching so close as to fly apart very fast.
      { distance_squared = 10.0f; }

      distance = sqrt (distance_squared);

      deltadX = massf[j] / distance_squared * deltaX / distance;
      deltadY = massf[j] / distance_squared * deltaY / distance;

      dXf[i] -= deltadX;
      dYf[i] -= deltadY;

      dXf[j] += deltadX;
      dYf[j] += deltadY;
    }
  }

  printf (".");

  return true;
}

bool Execute32Alg2 (void)
{ float distance_squared;
  float deltaX, deltaY;
  float deltadX, deltadY;
  float inv_denom;

  int i;
  int j;
  for (i = 0; i < gNumStars; i++)
  { for (j = i + 1; j < gNumStars; j++)
    { deltaX = Xf[i] - Xf[j];
      deltaY = Yf[i] - Yf[j];

      distance_squared = deltaX * deltaX + deltaY * deltaY;
      if (distance_squared <= 10.0f)
      { distance_squared = 10.0f; }

      inv_denom = sqrt (distance_squared) / (distance_squared * distance_squared);

      deltadX = (massf[j] * deltaX) * inv_denom;
      dXf[i] -= deltadX;
      dXf[j] += deltadX;

      deltadY = (massf[j] * deltaY) * inv_denom;
      dYf[i] -= deltadY;
      dYf[j] += deltadY;
    }
  }

  printf (".");
  
  return true;
}

void InitStars (void)
{ printf ("Initializing stars array...\r\n");
  int i, x, y;
  x = 10;
  y = 10;
  for (i = 0; i < gNumStars; i++)
  { Xf[i] = (float) x;
    Yf[i] = (float) y;
    
    x += 10;
    if (x > 1000)
    { x = 10;
      y += 10;
    }
    
    dXf[i] = 0.0f;
    dYf[i] = 0.0f;

    massf[i] = 1.0;
  }

  printf ("Done\r\n");
}
