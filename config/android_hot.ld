/* Ordem das funções quentes no libre5.so (lld; RE5_ANDROID_HOT_LAYOUT no CMakeLists.txt).
 * As seções .text$hNNNNN saem do run_lift.py (config/hot_functions.txt, da mais quente para a menos) e .text$h
 * do runtime (RE5_HOT_TEXT). Com INSERT o resto da ligação segue o padrão do lld. */
SECTIONS
{
  .text_hot : { *(SORT_BY_NAME(.text$h*)) }
}
INSERT AFTER .text;
