// Settings.h: interface for the CSettings class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_SETTINGS_H__85B4CD42_7F8E_11D5_A27E_0080AE000001__INCLUDED_)
#define AFX_SETTINGS_H__85B4CD42_7F8E_11D5_A27E_0080AE000001__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

class CSettings
{
public:
  CSettings();
  virtual ~CSettings();

  int LoadSettings (char *filename);
  int SaveSettings (char *filename);
  void ResetSettings (void);

  // Variables containing the information we wish to store
  // and retrieve.
  char m_OutputFile[256];
  char m_ResumeFile[256];
  int m_NumBodies;
  int m_MinX;
  int m_MinY;
  int m_MinZ;
  int m_MaxX;
  int m_MaxY;
  int m_MaxZ;
  int m_Bounded;
  int m_Scale;
  int m_BenchmarkMode;
  int m_Algorithm; // 0 = C++ float, 1 = SSE
  int m_TwoThreads; // 0 = single threaded, 1 = two threads
  char m_InitString[256];

private:
  // Functions to manage the data string.
  int WriteValue (const char *valuename, const char *valuedata);
  int WriteValue (const char *valuename, int valuedata);
  int WriteValue (const char *valuename, double valuedata);

  int ReadValue (const char *valuename, char *valuedata);
  int ReadValue (const char *valuename, int *valuedata);
  int ReadValue (const char *valuename, double *valuedata);

  CString m_FileData;
};

#endif // !defined(AFX_SETTINGS_H__85B4CD42_7F8E_11D5_A27E_0080AE000001__INCLUDED_)
