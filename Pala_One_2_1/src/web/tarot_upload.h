#ifndef PALA_WEB_TAROT_UPLOAD_H
#define PALA_WEB_TAROT_UPLOAD_H

// Mounts /tarot (page), /tarot-list, /tarot-upload?slot=N, /tarot-delete?slot=N.
void registerTarotRoutes();

// Close any open tmp file and clear per-session state.
void resetTarotUpload();

#endif
