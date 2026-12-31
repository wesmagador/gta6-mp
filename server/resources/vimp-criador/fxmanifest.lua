fx_version 'cerulean'
game 'common'
lua54 'yes'
version '1.1.0'
description 'Criacao do personagem na primeira entrada: sexo, rosto, corpo, cabelo e roupa. Fica no servidor, e muda-se no ponto do mapa.'

shared_scripts { 'shared/rostos.lua', 'shared/corpo.lua' }
client_scripts { 'client/catalogo.lua', 'client/main.lua' }
server_scripts { 'server/ponto.lua', 'server/main.lua' }

ui_page 'html/index.html'
files {
    'html/index.html',
    'html/style.css',
    'html/app.js',
}
