@echo off
rem Builds the documentation and serves it on http://127.0.0.1:8000. See docs\user-guide\documentation.md.
setlocal
python "%~dp0scripts\docs\build_docs.py" %*
set "DOCS_RESULT=%ERRORLEVEL%"
rem Keep the window open when the file was double-clicked and failed
if not "%DOCS_RESULT%"=="0" if "%~1"=="" pause
exit /b %DOCS_RESULT%
