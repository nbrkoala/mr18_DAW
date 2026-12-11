#pragma once

// JUCE 7 constrói juce::String(const char*) como CharPointer_ASCII, e
// juce::translate(const char*) usa esse construtor. Com fontes UTF-8 (acentos em
// português, Ç, Ø, etc.) os caracteres >127 viram "mojibake"/glyphs estranhos.
//
// A juce_LocalisedStrings.h só define TRANS se TRANS ainda não estiver definido.
// Por isso redefinimos TRANS para construir a chave em UTF-8.
// Inclua este cabeçalho ANTES dos cabeçalhos do JUCE.

#ifdef TRANS
    #undef TRANS
#endif

#define TRANS(stringLiteral) juce::translate (juce::String::fromUTF8 (stringLiteral))
