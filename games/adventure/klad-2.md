# Клад

- Source: [xbasoft PMK package](https://xvadim.github.io/xbasoft/pmk/klad-2.zip)
- Program: [klad-2.txt](klad-2.txt)
- Decoded from the Android emulator state file inside the package.

## Description

"Кладоискатель-2" - поиск сокровищ в лабиринте, который строит ПМК. Поле состоит из девяти этажей по семь клеток: вход находится у левой стены девятого этажа, выход - у левой стены первого.

Игрок перемещается влево, вверх или вправо переключателем `Р-ГРД-Г`, роет проходы и лестницы, собирает клады и старается выйти наружу. Неудачные провалы сбрасывают героя вниз, а итоговый счет показывает найденные сокровища.

## Import Note

This listing is kept as a separate source variant because its opcode sequence does not match the existing local listing by exact hash or by seven-command page set.

Nearest existing listing during import audit: `games/adventure/treasure-hunter-2-modern.txt` (82.9% similarity, edit distance 18).
