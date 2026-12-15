//sse broke

#include "stdafx.h"
#include "GravCalculator.h"
#include "MersenneTwister.h"

#include <math.h>
#include <conio.h>

#include <malloc.h>
#include <xmmintrin.h>
#include <emmintrin.h>

CGravCalculator::CGravCalculator (char *SettingsFile)
{ m_Settings.LoadSettings (SettingsFile);

  Xf = NULL;
  Yf = NULL;
  dXf = NULL;
  dYf = NULL;
  massf = NULL;
  aXf = NULL;
  aYf = NULL;
  
  m_DeltadX = NULL;
  m_DeltadY = NULL;
}

CGravCalculator::~CGravCalculator ()
{
}

void CGravCalculator::Run (void)
{ if (Xf != NULL || Yf != NULL ||
      dXf != NULL || dYf != NULL ||
      massf != NULL ||
      aXf != NULL || aYf != NULL)
  { return; }
  
  // First attempt to open the resume file for reading
  if (strcmp (m_Settings.m_ResumeFile, "null") != 0 &&
      m_ResumeFile.Open (m_Settings.m_ResumeFile, CFile::modeRead) != NULL)
  { if (m_OutputFile.Open (m_Settings.m_OutputFile, CFile::modeWrite | CFile::modeNoTruncate) == NULL)
    { m_ResumeFile.Close ();
      return;
    }

    m_OutputFile.SeekToEnd ();

    AllocateMemory ();
    InitStars (true);

    m_ResumeFile.Close ();
  }
  else
  { // If this fails, open the file for writing and start from the beginning.
    if (m_OutputFile.Open (m_Settings.m_OutputFile, CFile::modeWrite | CFile::modeCreate) == NULL)
    { return; }

    // Begin writing to the output file with the number of bodies present.
    m_OutputFile.Write (&m_Settings.m_NumBodies, sizeof (int));

    AllocateMemory ();
    InitStars ();
  }

  // Benchmarking
  LARGE_INTEGER li, li2, freq;
  QueryPerformanceCounter (&li);
  QueryPerformanceFrequency (&freq);

  // Begin main program loop
  int i;
  
  if (m_Settings.m_TwoThreads == 1)
  { // Initial state is non-signaled
    m_GoThread1 = CreateEvent (NULL, TRUE, FALSE, NULL);
    m_GoThread2 = CreateEvent (NULL, TRUE, FALSE, NULL);

    m_DoneThread1 = CreateEvent (NULL, TRUE, FALSE, NULL);
    m_DoneThread2 = CreateEvent (NULL, TRUE, FALSE, NULL);
    
    m_ExitThread = CreateEvent (NULL, TRUE, FALSE, NULL);

    // Threads will begin calculating the instant they are created
    m_Thread1 = (HANDLE) CreateThread (NULL, 0, CalculateThread1, this, 0, NULL);
    m_Thread2 = (HANDLE) CreateThread (NULL, 0, CalculateThread2, this, 0, NULL);

    SetEvent (m_GoThread1);
    SetEvent (m_GoThread2);

    for (i = 0;; i++)
    { // Wait for threads to signal m_DoneThread, indicating it's done with the current frame
      // When they signal m_DoneThread, they begin waiting on the m_GoThread objects
      WaitForSingleObject (m_DoneThread1, INFINITE);
      WaitForSingleObject (m_DoneThread2, INFINITE);
      
      ResetEvent (m_DoneThread1);
      ResetEvent (m_DoneThread2);

      if (ExecutePart2 () == false)
      { break; }

      if (_kbhit () != 0)
      { getch ();
        break;
      }

      printf ("%d\r\n", i);

      if (m_Settings.m_BenchmarkMode == 1 && i == 100)
      { break; }
      
      // Set the m_GoThread objects to signal the threads to begin calculating again
      SetEvent (m_GoThread1);
      SetEvent (m_GoThread2);
    }
    
    SetEvent (m_GoThread1);
    SetEvent (m_GoThread2);
    SetEvent (m_ExitThread);
  }
  else
  { for (i = 0;; i++)
    { if (m_Settings.m_Algorithm == 0)
      { if (Execute32 () == false)
        { break; }
      }
      else if (m_Settings.m_Algorithm == 1)
      { if (ExecuteSSE () == false)
        { break; }
      }

      if (_kbhit () != 0)
      { getch ();
        break;
      }

      if (i & 16 && i & 8 && i & 4 && i & 2 && i & 1)
      { printf ("%d\r\n", i); }

      if (m_Settings.m_BenchmarkMode == 1 && i == 100)
      { break; }
    }
  }

  QueryPerformanceCounter (&li2);

  // Benchmarking
  if (m_Settings.m_BenchmarkMode == 1 && i == 100)
  { double deltaT = (double) ((double) li2.QuadPart - (double) li.QuadPart) / (double) freq.QuadPart;
    double fps = (double) i / deltaT;
    printf ("%d frames, %f seconds, %f fps\n", i, deltaT, fps);
  }
  
  WriteResumeFile ();

  DeallocateMemory ();
  m_OutputFile.Close ();
}

void CGravCalculator::AllocateMemory (void)
{ // Allocate memory and initialize
  Xf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies, 16);
  Yf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies, 16);
  dXf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies, 16);
  dYf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies, 16);
  massf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies, 16);
  aXf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies * 4, 16);
  aYf = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies * 4, 16);
  
  m_DeltadX = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies * m_Settings.m_NumBodies, 16);
  m_DeltadY = (float *) _aligned_malloc (sizeof (float) * m_Settings.m_NumBodies * m_Settings.m_NumBodies, 16);
}

void CGravCalculator::DeallocateMemory (void)
{ // Deallocate memory and shutdown
  _aligned_free (Xf);     Xf = NULL;
  _aligned_free (Yf);     Yf = NULL;
  _aligned_free (dXf);    dXf = NULL;
  _aligned_free (dYf);    dYf = NULL;
  _aligned_free (massf);  massf = NULL;
  _aligned_free (aXf);     aXf = NULL;
  _aligned_free (aYf);     aYf = NULL;
  
  _aligned_free (m_DeltadX); m_DeltadX = NULL;
  _aligned_free (m_DeltadY); m_DeltadY = NULL;
}

void CGravCalculator::InitStars (bool resume)
{ printf ("Initializing stars array...\r\n");

  // If we are starting from the beginning, initialize the stars
  // according to the value of m_InitString
  if (resume == false)
  { if (strcmp (m_Settings.m_InitString, "uniform") == 0)
    { InitStarsUniform (); }
    else
    { InitStarsUserDefined (); }
  }
  else // If we are continuing from where we left off, then read in the appropriate data
  { InitStarsFromFile (); }

  printf ("Done\r\n");
}

void CGravCalculator::InitStarsUniform (void)
{ MTRand rnd;
  int i;
  for (i = 0; i < m_Settings.m_NumBodies; i++)
  { if (m_Settings.m_MaxX - m_Settings.m_MinX > 0)
    { aXf[i * 4] = Xf[i] = (float) (rnd.rand (m_Settings.m_MaxX - m_Settings.m_MinX) + m_Settings.m_MinX); }
    else
    { aXf[i * 4] = Xf[i] = 0; }
    
    if (m_Settings.m_MaxY - m_Settings.m_MinY > 0)
    { aYf[i * 4] = Yf[i] = (float) (rnd.rand (m_Settings.m_MaxY - m_Settings.m_MinY) + m_Settings.m_MinY); }
    else
    { aYf[i * 4] = Yf[i] = 0; }
    
    dXf[i] = (float) rnd.rand (0.1) - (float) rnd.rand (0.1);
    dYf[i] = (float) rnd.rand (0.1) - (float) rnd.rand (0.1);
  
    massf[i] = 1.0;
  }
}

void CGravCalculator::InitStarsFromFile (void)
{ m_ResumeFile.Read (Xf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Read (Yf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Read (dXf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Read (dYf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Read (massf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Read (aXf, m_Settings.m_NumBodies * sizeof (float) * 4);
  m_ResumeFile.Read (aYf, m_Settings.m_NumBodies * sizeof (float) * 4);
}

void CGravCalculator::InitStarsUserDefined (void)
{ CString str = m_Settings.m_InitString;
  CStringArray array;
  Tokenize (str, "\t", &array);

  CStringArray *settings = new CStringArray[array.GetCount ()];
  int i;
  for (i = 0; i < array.GetCount (); i++)
  { Tokenize (array.GetAt (i), ",", &settings[i]); }
  
  int startindex = 0, number;
  for (i = 0; i < array.GetCount (); i++)
  { number = atoi (settings[i].GetAt (0));
    InitStarCluster (startindex, &settings[i]);
    startindex += number;
  }
  
  delete [] settings;
}

void CGravCalculator::InitStarCluster (int startIndex, const CStringArray *settings)
{ double x, y, dx, dy, dxf, dyf, rotationVel;
  int number;
  double radius, falloff;

  number = atoi (settings->GetAt (0));
  x = atof (settings->GetAt (1));
  y = atof (settings->GetAt (2));
  dx = atof (settings->GetAt (3));
  dy = atof (settings->GetAt (4));
  dxf = atof (settings->GetAt (5));
  dyf = atof (settings->GetAt (6));
  rotationVel = atof (settings->GetAt (7));
  radius = atof (settings->GetAt (8));
  falloff = atof (settings->GetAt (9));

  int i;                           // Index of current star
  int curStart = startIndex;       // Index to begin filling
  int prevNum = number;
  int oldNum;
  int curNum = (int) ((number - 0) * falloff);   // Number of stars to fill
  double curRadius = radius;       // Current maximum distance

  double xdist, ydist;
  MTRand rnd;

  int numStarsDefined = 0;
  double theta, curStarRadius, factor;

  // Sample.  Falloff = .95, number of stars = 500.
  // (500 - 0) * .95 = 475
  // (500 - 475) * .95 = 23
  // (25 - 23) * .95 = 1
  // (2 - 1) * .95 = 0 => 1
  for (;;)
  { printf ("curStart: %d curNum: %d prevNum: %d\r\n", curStart, curNum, prevNum);

    for (i = curStart; i < curStart + curNum; i++)
    { do
      { xdist = rnd.rand (curRadius) - rnd.rand (curRadius);
        ydist = rnd.rand (curRadius) - rnd.rand (curRadius);
      } while (sqrt (xdist * xdist + ydist * ydist) > curRadius);
      
      Xf[i] = (float) (x + xdist);
      Yf[i] = (float) (y + ydist);

      dXf[i] = (float) (dx + rnd.rand (dxf) - rnd.rand (dxf));
      dYf[i] = (float) (dy + rnd.rand (dyf) - rnd.rand (dyf));
      
      if (rotationVel != 0.0)
      { curStarRadius = sqrt ((Xf[i] - x) * (Xf[i] - x) + (Yf[i] - y) * (Yf[i] - y));
        theta = atan2 (y - Yf[i], x - Xf[i]);
        theta = 90.0 - theta;
        
        factor = curRadius / curStarRadius;
        if (factor >= 1.0)
        { factor = 1.0; }
        dXf[i] += (float) (cos (theta) * rotationVel * factor);
        dYf[i] -= (float) (sin (theta) * rotationVel * factor);
      }

      massf[i] = 1.0f;
      
      numStarsDefined++;
    }

    curRadius += radius; // Increase the radius by one level.
    curStart += curNum;  // Move forward the initial array index.
    
    oldNum = curNum;     // Save the current number of stars
    curNum = (int) ((prevNum - curNum) * falloff); // Reduce the current number
    prevNum = prevNum - oldNum;

    if (curNum == 0) // There should always be at least one star.
    { curNum = 1; }

    // Break when we have exhausted.  Fewer iterations will pass with a high
    // falloff value (.95), more iterations will pass with a low falloff value (e.g. .05)
    if (curStart + curNum > number + startIndex)
    { break; }
  }
  
  printf ("Defined %d stars\r\n", numStarsDefined);
}

void CGravCalculator::Tokenize (const CString &str, const CString &tokens, CStringArray *array)
{ CString token;

  int curPos = 0;
  token = str.Tokenize (tokens, curPos);
  while (token != "")
  { array->Add (token);
    token = str.Tokenize (tokens, curPos);
  }
}

void CGravCalculator::WriteResumeFile (void)
{ if (strcmp (m_Settings.m_ResumeFile, "null") == 0)
  { return; }

  if (m_ResumeFile.Open (m_Settings.m_ResumeFile, CFile::modeCreate | CFile::modeWrite) == NULL)
  { return; }
  
  m_ResumeFile.Write (Xf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Write (Yf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Write (dXf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Write (dYf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Write (massf, m_Settings.m_NumBodies * sizeof (float));
  m_ResumeFile.Write (aXf, m_Settings.m_NumBodies * sizeof (float) * 4);
  m_ResumeFile.Write (aYf, m_Settings.m_NumBodies * sizeof (float) * 4);

  m_ResumeFile.Close ();
}

bool CGravCalculator::Execute32 (void)
{ float distance_squared;
  float deltaX, deltaY;
  float deltadX, deltadY;
  float inv_denom;

  int i;
  int j;
  for (i = 0; i < m_Settings.m_NumBodies; i++)
  { for (j = i + 1; j < m_Settings.m_NumBodies; j++)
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
  
  return ExecutePart2 ();
}

bool CGravCalculator::ExecuteSSE (void)
{ __m128 *mXj = (__m128 *) Xf;
  __m128 *mYj = (__m128 *) Yf;
  __m128 *mmassj = (__m128 *) massf;
  float *mDeltadX = m_DeltadX;
  float *mDeltadY = m_DeltadY;

  __m128 m1, m2, m3, m4, m5, m6, m7, m8;
  
  //__declspec (align (16)) float deltadX[4];
  //__declspec (align (16)) float deltadY[4];
  
  int i, j, k;
  k = 0;
  for (i = 0; i < m_Settings.m_NumBodies; i++)
  { mXj = (__m128 *) Xf;
    mYj = (__m128 *) Yf;
    mmassj = (__m128 *) massf;
    for (j = 0; j < m_Settings.m_NumBodies - 3; j += 4)
    { if (i >= j && i <= j + 3)
      { *mXj++;
        *mYj++;
        *mmassj++;
        continue;
      }
      
      // four copies of one star from i
      m1 = _mm_load1_ps (&aXf[k]);  // m1 = four copies of x coord of i'th star
      m2 = _mm_load1_ps (&aYf[k]);  // m2 = four copies of y coord of i'th star
      
      m3 = _mm_sub_ps (m1, *mXj); // m3 = x[i,i,i,i] - x[j,j+1,j+2,j+3]
      m4 = _mm_sub_ps (m2, *mYj); // m4 = y[i,i,i,i] - y[j,j+1,j+2,j+3]

      m5 = _mm_mul_ps (m3, m3); // m5 = (x[i,i,i,i] - x[j,j+1,j+2,j+3])^2
      m6 = _mm_mul_ps (m4, m4); // m6 = (y[i,i,i,i] - y[j,j+1,j+2,j+3])^2

      m7 = _mm_add_ps (m5, m6); // m7 = (x[i,i,i,i] - x[j,j+1,j+2,j+3])^2 + (y[i,i,i,i] - y[j,j+1,j+2,j+3])^2

      m8 = _mm_sqrt_ps (m7);    // m8 = sqrt ((x[i,i,i,i] - x[j,j+1,j+2,j+3])^2 + (y[i,i,i,i] - y[j,j+1,j+2,j+3])^2)
      m5 = _mm_mul_ps (m7, m7); // m5 = distance^4

      m6 = _mm_div_ps (m8, m5); // m6 = inv_denom

      m7 = _mm_mul_ps (*mmassj, m3); // m7 = *massj * (x[i,i,i,i] - x[j,j+1,j+2,j+3])
      m8 = _mm_mul_ps (*mmassj, m4); // m8 = *massj * (y[i,i,i,i] - y[j,j+1,j+2,j+3])

      m1 = _mm_mul_ps (m7, m6);
      m2 = _mm_mul_ps (m8, m6);

      //_mm_store_ps (mDeltadX, m1);
      //_mm_store_ps (mDeltadY, m2);
      
      *mXj++;
      *mYj++;
      *mmassj++;
      
      *mDeltadX += 4;
      *mDeltadY += 4;
    }

    k += 4;
  }
  
  /*k = 0;
  for (i = 0; i < m_Settings.m_NumBodies; i++)
  { for (j = 0; j < m_Settings.m_NumBodies - 3; j += 4)
    { if (i >= j && i <= j + 3)
      { continue; }

      dXf[i] -= m_DeltadX[k] + m_DeltadX[k + 1] + m_DeltadX[k + 2] + m_DeltadX[k + 3];
      dYf[i] -= m_DeltadY[k] + m_DeltadY[k + 1] + m_DeltadY[k + 2] + m_DeltadY[k + 3];

      k += 4;
    }
  }*/
  
  return ExecutePart2 ();
}

bool CGravCalculator::ExecutePart2 ()
{ int i;
  for (i = 0; i < m_Settings.m_NumBodies; i++)
  { Xf[i] += dXf[i];
    Yf[i] += dYf[i];

    aXf[i * 4] = Xf[i];
    aYf[i * 4] = Yf[i];

    if (m_Settings.m_Bounded == 1)
    { if (Xf[i] > m_Settings.m_MaxX)
      { Xf[i] -= m_Settings.m_MaxX - m_Settings.m_MinX; }
      else if (Xf[i] < m_Settings.m_MinX)
      { Xf[i] += m_Settings.m_MaxX - m_Settings.m_MinX; }
      if (Yf[i] > m_Settings.m_MaxY)
      { Yf[i] -= m_Settings.m_MaxY - m_Settings.m_MinY; }
      else if (Yf[i] < m_Settings.m_MinY)
      { Yf[i] += m_Settings.m_MaxY - m_Settings.m_MinY; }
    }
  }
  
  try
  { m_OutputFile.Write (Xf, sizeof (float) * m_Settings.m_NumBodies);
    m_OutputFile.Write (Yf, sizeof (float) * m_Settings.m_NumBodies);
    //m_OutputFile.Write (Zf, sizeof (float) * m_Settings.m_NumBodies);
  }
  catch (CException *e)
  { e->Delete ();
    return false;
  }

  printf (".");
  return true;
}

unsigned long WINAPI CGravCalculator::CalculateThread1 (void *calculator)
{ CGravCalculator *calc = (CGravCalculator *) calculator;
  calc->CalcThread1Local ();
  return 0;
}

unsigned long WINAPI CGravCalculator::CalculateThread2 (void *calculator)
{ CGravCalculator *calc = (CGravCalculator *) calculator;
  calc->CalcThread2Local ();
  return 0;
}

void CGravCalculator::CalcThread1Local (void)
{ for (;;)
  { if (WaitForSingleObject (m_ExitThread, 0) == WAIT_OBJECT_0)
    { break; }
    WaitForSingleObject (m_GoThread1, INFINITE);
    if (WaitForSingleObject (m_ExitThread, 0) == WAIT_OBJECT_0)
    { break; }

    RunThread (0);
    ResetEvent (m_GoThread1);
    SetEvent (m_DoneThread1);
  }
}

void CGravCalculator::CalcThread2Local (void)
{ for (;;)
  { if (WaitForSingleObject (m_ExitThread, 0) == WAIT_OBJECT_0)
    { break; }
    WaitForSingleObject (m_GoThread2, INFINITE);
    if (WaitForSingleObject (m_ExitThread, 0) == WAIT_OBJECT_0)
    { break; }

    RunThread (1);
    ResetEvent (m_GoThread2);
    SetEvent (m_DoneThread2);
  }
}

bool CGravCalculator::RunThread (int phase)
{ float distance_squared;
  float deltaX, deltaY;
  float deltadX, deltadY;
  float inv_denom;

  int i;
  int j;

  for (i = phase; i < m_Settings.m_NumBodies; i += 2)
  { for (j = i + 1; j < m_Settings.m_NumBodies; j++)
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

  printf ("%d", phase);
  
  return true;
}