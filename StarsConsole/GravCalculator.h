#ifndef GRAVCALCULATOR_H
#define GRAVCALCULATOR_H

#include "Settings.h"

class CGravCalculator
{
public:
  CGravCalculator (char *SettingsFile);
  ~CGravCalculator ();

  void Run (void);

private:
  float *Xf, *Yf, *dXf, *dYf, *massf;
  float *aXf, *aYf;
  float *m_DeltadX, *m_DeltadY;

  CSettings m_Settings;
  CFile m_ResumeFile, m_OutputFile;

  void AllocateMemory (void);
  void DeallocateMemory (void);

  void InitStars (bool resume = false);
  void InitStarsUniform (void);
  void InitStarsFromFile (void);
  void InitStarsUserDefined (void);
   void Tokenize (const CString &str, const CString &tokens, CStringArray *array);
   void InitStarCluster (int startIndex, const CStringArray *settings);
  void WriteResumeFile (void);

  bool Execute32 (void);
  bool Execute64 (void);
  bool ExecuteSSE (void);
  bool ExecuteSSE2 (void);

  bool ExecutePart2 (void);
  
  HANDLE m_Thread1, m_Thread2;
  HANDLE m_GoThread1, m_GoThread2;     // Nonsignaled = Done, Signaled = Time to run
  HANDLE m_DoneThread1, m_DoneThread2; // Nonsignaled = Running, Signaled = Done
  HANDLE m_ExitThread;                 // Nonsignaled = Don't exit, Signaled = exit

  static unsigned long WINAPI CalculateThread1 (void *calculator);
  static unsigned long WINAPI CalculateThread2 (void *calculator);
  
  void CalcThread1Local (void);
  void CalcThread2Local (void);
  
  bool RunThread (int phase);
};

#endif