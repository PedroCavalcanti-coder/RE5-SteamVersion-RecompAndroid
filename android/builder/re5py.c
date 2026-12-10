/* libre5py.so: o interpretador Python do gerador de código no celular.
 *
 * O Android (targetSdk >= 29) só executa programas que vieram no APK, na pasta de bibliotecas
 * nativas, e só com nome lib*.so. Este executável é isso: um main() que entrega tudo ao
 * Py_BytesMain da libpython3.14.so oficial (python.org), que fica ao lado dele (rpath $ORIGIN).
 * PYTHONHOME, PYTHONPATH e LD_LIBRARY_PATH vêm de quem o chama (BuildService.java).
 * Montado por scripts/build_android_compiler.py launcher.
 */
#include <Python.h>

int main(int argc, char **argv)
{
    return Py_BytesMain(argc, argv);
}
