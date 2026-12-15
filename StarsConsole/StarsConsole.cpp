// StarsConsole.cpp : Defines the entry point for the console application.
//

#include "stdafx.h"
#include "GravCalculator.h"
#include "StarsConsole.h"
#include <conio.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

/////////////////////////////////////////////////////////////////////////////
// The one and only application object

CWinApp theApp;

using namespace std;

int _tmain(int argc, TCHAR* argv[], TCHAR* envp[])
{ // initialize MFC and print and error on failure
  if (!AfxWinInit(::GetModuleHandle(NULL), NULL, ::GetCommandLine(), 0))
  { return 1; }

  CGravCalculator calc ("Settings.ini");
  calc.Run ();
  getch ();

  return 0;
}


