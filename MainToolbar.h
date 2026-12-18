// MainToolbar.h : main toolbar images drawn in code (tile, line icon, label) instead of res\Toolbar.bmp.
//Notes: docs/CPP_PROGRAMMING_NOTES.md, "Main toolbar".

#if !defined(MAINTOOLBAR_H_INCLUDED)
#define MAINTOOLBAR_H_INCLUDED

//Image width that fits the visible buttons into clientWidth (extraPx = dropdown arrows).
int MainToolbarImageWidth(int clientWidth,int buttons,int extraPx);
//Sizes the bar for imageWidth and sets its normal / hot / disabled image lists (kept in lists[3]).
void MainToolbarApply(CToolBar &bar,int imageWidth,CImageList *lists);

#endif
