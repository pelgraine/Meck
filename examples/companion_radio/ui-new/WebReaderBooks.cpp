// WebReaderBooks.cpp
// The web reader's link to the book reader, for files it downloads to /books.
#ifdef MECK_WEB_READER
#include "UITask.h"
#include "TextReaderScreen.h"

extern UITask ui_task;   // main.cpp

void webReaderBookSaved(const char* name, bool done) {
  TextReaderScreen* reader = (TextReaderScreen*)ui_task.getTextReaderScreen();
  if (reader) reader->bookFileChanged(name, done);
}

void webReaderOpenBookList() {
  TextReaderScreen* reader = (TextReaderScreen*)ui_task.getTextReaderScreen();
  if (!reader) return;
  reader->showBooksRoot();
  ui_task.gotoTextReader();
}
#endif