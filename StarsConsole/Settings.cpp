// Settings.cpp: implementation of the CSettings class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "Settings.h"

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

//////////////////////////////////////////////////////////////////////
// Construction / Destruction
//////////////////////////////////////////////////////////////////////

CSettings::CSettings()
{ ResetSettings ();
}

CSettings::~CSettings()
{
}

int CSettings::LoadSettings (char *filename)
{ ResetSettings ();

  char *buffer;
  CFile file;
  if (file.Open (filename, CFile::modeRead) == 0)
  { // Save the default settings.
    SaveSettings (filename);
    if (file.Open (filename, CFile::modeRead) == 0)
    { return 1; }
  }

  int filelength = (int) file.GetLength ();
  buffer = new char[filelength + 1];
  memset (buffer, 0, filelength + 1);
  file.Read (buffer, filelength);
  file.Close ();
  m_FileData = buffer;
  delete [] buffer;
  
  // Delete all '\r' characters if present.
  for (;;)
  { int spot = m_FileData.Find ("\r");
    if (spot == -1)
    { break; }
    m_FileData.Delete (spot);
  }

  // m_FileData is now filled.  Now we can interpret the data
  ReadValue ("m_OutputFile", m_OutputFile);
  ReadValue ("m_ResumeFile", m_ResumeFile);
  ReadValue ("m_NumBodies", &m_NumBodies);
  ReadValue ("m_MinX", &m_MinX);
  ReadValue ("m_MinY", &m_MinY);
  ReadValue ("m_MinZ", &m_MinZ);
  ReadValue ("m_MaxX", &m_MaxX);
  ReadValue ("m_MaxY", &m_MaxY);
  ReadValue ("m_MaxZ", &m_MaxZ);
  ReadValue ("m_Bounded", &m_Bounded);
  ReadValue ("m_Scale", &m_Scale);
  ReadValue ("m_BenchmarkMode", &m_BenchmarkMode);
  ReadValue ("m_Algorithm", &m_Algorithm);
  ReadValue ("m_TwoThreads", &m_TwoThreads);
  ReadValue ("m_InitString", m_InitString);

  return 0;
}

int CSettings::SaveSettings (char *filename)
{ m_FileData = "";

  // First, fill the string with all the current values.
  WriteValue ("m_OutputFile", m_OutputFile);
  WriteValue ("m_ResumeFile", m_ResumeFile);
  WriteValue ("m_NumBodies", m_NumBodies);
  WriteValue ("m_MinX", m_MinX);
  WriteValue ("m_MinY", m_MinY);
  WriteValue ("m_MinZ", m_MinZ);
  WriteValue ("m_MaxX", m_MaxX);
  WriteValue ("m_MaxY", m_MaxY);
  WriteValue ("m_MaxZ", m_MaxZ);
  WriteValue ("m_Bounded", m_Bounded);
  WriteValue ("m_Scale", m_Scale);
  WriteValue ("m_BenchmarkMode", m_BenchmarkMode);
  WriteValue ("m_Algorithm", m_Algorithm);
  WriteValue ("m_TwoThreads", m_Algorithm);
  WriteValue ("m_InitString", m_InitString);

  // Now save the file to the disk.
  CFile file;
  if (file.Open (filename, CFile::modeCreate | CFile::modeWrite) == 0)
  { return 1; }
  file.Write ((char *) m_FileData.operator LPCTSTR (), m_FileData.GetLength ());

  file.Close ();
  return 0;
}

void CSettings::ResetSettings (void)
{ strcpy (m_OutputFile, "Output.dat");
  strcpy (m_ResumeFile, "Output Resume.dat");
  m_NumBodies = 50;
  m_MinX = 0;
  m_MinY = 0;
  m_MinZ = 0;
  m_MaxX = 500;
  m_MaxY = 500;
  m_MaxZ = 500;
  m_Bounded = 0;
  m_Scale = 1;
  m_BenchmarkMode = 0;
  m_Algorithm = 0;
  m_TwoThreads = 1;
  strcpy (m_InitString, "uniform");
}

int CSettings::WriteValue (const char *valuename, const char *valuedata)
{ CString str;
  str.Format ("%s=%s\n", valuename, valuedata);
  m_FileData += str;
  return 0;
}

int CSettings::WriteValue (const char *valuename, int valuedata)
{ CString str;
  str.Format ("%s=%d\n", valuename, valuedata);
  m_FileData += str;
  return 0;
}

int CSettings::WriteValue (const char *valuename, double valuedata)
{ CString str;
  str.Format ("%s=%.15f\n", valuename, valuedata);
  m_FileData += str;
  return 0;
}

int CSettings::ReadValue (const char *valuename, char *valuedata)
{ int pos = m_FileData.Find (valuename);
  if (pos == -1)
  { return 1; }

  pos += strlen (valuename);

  if (m_FileData.GetAt (pos) != '=')
  { return 2; }

  pos++;

  int i;
  CString value;
  for (i = pos; i < m_FileData.GetLength (); i++)
  { if (m_FileData.GetAt (i) == '\n')
    { break; }

    value += m_FileData.GetAt (i);
  }

  strcpy (valuedata, (char *) value.operator LPCTSTR ());

  return 0;
}

int CSettings::ReadValue (const char *valuename, int *valuedata)
{ int pos = m_FileData.Find (valuename);
  if (pos == -1)
  { return 1; }

  pos += strlen (valuename);

  if (m_FileData.GetAt (pos) != '=')
  { return 2; }

  pos++;

  int i;
  CString value;
  for (i = pos; i < m_FileData.GetLength (); i++)
  { if (isdigit (m_FileData.GetAt (i)) == 0)
    { break; }

    value += m_FileData.GetAt (i);
  }

  *valuedata = atoi ((char *) value.operator LPCTSTR ());

  return 0;
}

int CSettings::ReadValue (const char *valuename, double *valuedata)
{ int pos = m_FileData.Find (valuename);
  if (pos == -1)
  { return 1; }

  pos += strlen (valuename);

  if (m_FileData.GetAt (pos) != '=')
  { return 2; }

  pos++;

  int i;
  CString value;
  for (i = pos; i < m_FileData.GetLength (); i++)
  { if (isdigit (m_FileData.GetAt (i)) == 0 && m_FileData.GetAt (i) != '.')
    { break; }

    value += m_FileData.GetAt (i);
  }

  *valuedata = atof ((char *) value.operator LPCTSTR ());

  return 0;
}