#!/bin/sh
# tools/gpu_passes/rodar_adreno.sh <pasta do NDK> <serial> [cadeias]: num Snapdragon, recursos da GPU e custo de passe x compute x
# blit para os mips (gpu_passes.c) e os cubos (gpu_cubes.c), com o driver do SISTEMA (a Turnip escolhida no app não vale aqui).
#
# Como ler (vk2_profile.c, em "com um passe de cena", descontada a linha "so a cena"):
#   "limpo: passe DONT_CARE (Adreno)"  = o padrão atual do perfil Adreno (RE5VK2_MIPGEN=0 RE5VK2_MIP_DONTCARE=1)
#   "vk2 novo: mipgen por compute"     = o padrão da Mali (RE5VK2_MIPGEN=1)
#   Se o compute ganhar com folga nas duas tabelas, o padrão da Adreno em vk2_profile.c está errado: trocar mip_compute.
# Deixe o aparelho frio e repita 3 vezes: o governador da GPU muda o clock no meio.
set -e
D=$(dirname "$0")
cd "$D/../.."
sh tools/gpu_passes/rodar.sh "$1" "$2" "${3:-12}"
echo
sh tools/gpu_passes/rodar_cubos.sh "$1" "$2"
