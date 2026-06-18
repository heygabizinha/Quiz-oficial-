#include <stdio.h>  // funções padrão (printf, snprintf)
#include <string.h>  // manipulação de memória e strings (memset)
#include <stdbool.h>   // tipo bool (true/false)

#include "freertos/FreeRTOS.h" // sistema de tarefas do ESP32
#include "freertos/task.h" // delays e tarefas
#include "driver/gpio.h" // controle dos pinos GPIO
#include "esp_log.h" // logs no monitor serial
#include "esp_random.h" // números aleatórios do ESP32
#include "esp_rom_sys.h" // delay em microsegundos


//  Pinagem do LCD
#define LCD_RS 14   // seleciona se é comando ou dado no LCD
#define LCD_EN 27   // habilita leitura do LCD
#define LCD_D4 26   // linha de dados D4
#define LCD_D5 25   // linha de dados D5
#define LCD_D6 33   // linha de dados D6
#define LCD_D7 32   // linha de dados D7

// Pinagem dos leds
#define LED_VERDE 2     // LED de acerto
#define LED_VERMELHO 5  // LED de erro

// Pinagem dos botões
#define BOTAO_SIM 18    // botão SIM (resposta verdadeira)
#define BOTAO_NAO 19    // botão NÃO (resposta falsa)

static const char *TAG = "QUIZ";

// Caracteres novos (coração, estrela, certinho e errado)
uint8_t char_star[8] = { //estrela
    0b00100,
    0b10101,
    0b01110,
    0b11111,
    0b01110,
    0b10101,
    0b00100,
    0b00000
};

uint8_t char_heart[8] = { //coração
    0b00000,
    0b01010,
    0b11111,
    0b11111,
    0b01110,
    0b00100,
    0b00000,
    0b00000
};

uint8_t char_check[8] = { //certinho
    0b00000,
    0b00001,
    0b00011,
    0b10110,
    0b11100,
    0b01000,
    0b00000,
    0b00000
};

uint8_t char_x[8] = { //errado
    0b00000,
    0b10001,
    0b01010,
    0b00100,
    0b01010,
    0b10001,
    0b00000,
    0b00000
};

//Os estados do jogo (menu, selecionar resposta, questão, aguardar e o final do jogo)
typedef enum {
    STATE_MENU,
    STATE_SELECT,
    STATE_QUESTION,
    STATE_WAIT,
    STATE_FINAL
} state_t;

state_t state;
state_t last_state = -1;

// ================= LCD LOW LEVEL =================
void lcd_enable()
{
    gpio_set_level(LCD_EN, 1);
    esp_rom_delay_us(5);
    gpio_set_level(LCD_EN, 0);
    esp_rom_delay_us(100);
}

void lcd_nibble(uint8_t nibble)
{
    gpio_set_level(LCD_D4, (nibble >> 0) & 1);
    gpio_set_level(LCD_D5, (nibble >> 1) & 1);
    gpio_set_level(LCD_D6, (nibble >> 2) & 1);
    gpio_set_level(LCD_D7, (nibble >> 3) & 1);
}

void lcd_send(uint8_t val, uint8_t mode)
{
    gpio_set_level(LCD_RS, mode);

    lcd_nibble(val >> 4);
    lcd_enable();

    lcd_nibble(val & 0x0F);
    lcd_enable();
}

void lcd_cmd(uint8_t cmd)
{
    lcd_send(cmd, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
}

void lcd_clear()
{
    lcd_cmd(0x01);
    vTaskDelay(pdMS_TO_TICKS(2));
}

void lcd_set_cursor(int row, int col)
{
    uint8_t addr;

    switch(row)
    {
        case 0: addr = 0x80 + col; break;
        case 1: addr = 0xC0 + col; break;
        case 2: addr = 0x94 + col; break;
        case 3: addr = 0xD4 + col; break;
        default: addr = 0x80 + col;
    }

    lcd_cmd(addr);
}

void lcd_print(const char *txt)
{
    while(*txt)
        lcd_send(*txt++, 1);
}

// ================= CGRAM =================
void lcd_create_char(uint8_t location, uint8_t charmap[])
{
    location &= 0x7;

    lcd_cmd(0x40 | (location << 3));

    for(int i = 0; i < 8; i++)
        lcd_send(charmap[i], 1);
}

// ================= INIT =================
void lcd_init()
{
    vTaskDelay(pdMS_TO_TICKS(50));

    gpio_set_direction(LCD_RS, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_EN, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D4, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D5, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D6, GPIO_MODE_OUTPUT);
    gpio_set_direction(LCD_D7, GPIO_MODE_OUTPUT);

    lcd_nibble(0x03); lcd_enable();
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_nibble(0x03); lcd_enable();
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_nibble(0x03); lcd_enable();
    vTaskDelay(pdMS_TO_TICKS(5));

    lcd_nibble(0x02); lcd_enable();

    lcd_cmd(0x28);
    lcd_cmd(0x0C);
    lcd_cmd(0x06);
    lcd_clear();

    // Caracteres
    lcd_create_char(0, char_star);//estrela
    lcd_create_char(1, char_heart);//coração
    lcd_create_char(2, char_check);//certinho
    lcd_create_char(3, char_x);//errado


}

// ================= GPIO =================
void gpio_init()
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL<<BOTAO_SIM) | (1ULL<<BOTAO_NAO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&io);

    gpio_set_direction(LED_VERDE, GPIO_MODE_OUTPUT);
    gpio_set_direction(LED_VERMELHO, GPIO_MODE_OUTPUT);
}

// ================= BOTÃO =================
bool botao(int pin)
{
    if(gpio_get_level(pin) == 0)
    {
        vTaskDelay(pdMS_TO_TICKS(40));

        if(gpio_get_level(pin) == 0)
        {
            while(gpio_get_level(pin) == 0)
                vTaskDelay(pdMS_TO_TICKS(10));

            return true;
        }
    }
    return false;
}

// Perguntas do quiz
typedef struct {
    const char *l1; //As linhas que as perguntas vão ficar, nesse caso optei em duas linhas para as perguntas ficarem maiores e por estética também
    const char *l2;
    bool resposta; // Fala se a resposta da pergunta e verdadeira ou falsa
} Pergunta;

Pergunta eletro[10] = {
    {"      LED e um", "       diodo?", true},
    {"   Curto circuito", "   queima placa?", true},
    {"    Corrente DC", "      varia?", false},
    {"   Volt e unidade", "     de tensao?", true},
    {"    Fio eletrico", "     e isolante?", false},
    {"  LED funciona sem", "     resistor?", false},
    {"  Capacitor guarda", "      energia?", true},
    {"      Ohm mede", "    resistencia?", true},
    {"  Terra e fase sao", "      iguais?", false},
    {"   Fonte AC gera", " corrente alternada?", true}
};

Pergunta geografia[10] = {
    {"   Brasil fica na", "      America?", true},
    {"   Japao fica na", "      Europa?", false},
    {"      Saara e", "      deserto?", true},
    {"   Groenlandia e", "      um pais?", false},
    {"      Africa e", "     continente?", true},
    {"  Russia fica em ", " dois continentes?", true},
    {"    Russia e uma", "       ilha?", false},
    {"   Amazonia fica", "   so no Brasil?", false},
    {"  Oceano Pacifico ", "     e o maior?", true},
    {"   Egito fica na", "       Asia?", false}
};

Pergunta aleatorio[10] = {
    {"864 * 639 e igual a", "      550.096?", false},
    {"    Agua ferve a", "       100C?", true},
    {"   Sol e planeta", "    do sistema?", false},
    {"    A Lua e uma", "      estrela?", false},
    {"     Dia tem 24", "       horas?", true},
    {"  Computador pensa", "      sozinho?", false},
    {"   C e linguagem", "    programacao?", true},
    {"  O Planeta Terra", "      e plana?", false},
    {"    O iPhone foi","  lancado em 2007?", true},
    {"   Brasil fica na", "      Europa?", false}
};

Pergunta culinaria[10] = {
    {"O molho Bearnaise e", "     holandesa?", true},
    {"  Chocolate branco", "    tem cacau?", false},
    {" Cuscuz marroquino", "    e de arroz?", false},
    {"   Merengue suico", "    e aquecido?", true},
    {"     Risoto usa", "   arroz arborio?", true},
    {"  Acucar mascavo e", "diferente do branco?", true},
    {" Macaron e macarao", "    sao iguais?", false},
    {"   Massa folhada", "   leva fermento?", false},
    {"     Cafe e uma", "       fruta?", false},
    {"      Feijao e", "    leguminosa?", true}
};

Pergunta games[10] = {
    {"     Mario e da", "     Nintendo?", true},
    {"    Minecraft e", "       jogo?", true},
    {"      PS5 e da", "     Microsoft?", false},
    {"     Pac-Man e", "    personagem?", true},
    {"     Xbox e da", "       Sony?", false},
    {"Game Boy antigamente", "   era colorido?", false},
    {"    Zelda e jogo", "    de corrida?", false},
    {"  Sonic nasceu na", "     Nintendo?", false},
    {"    Pokemon tem", "    criaturas?", true},
    {"    GTA e sobre", "      fazenda?", false}
};

Pergunta esportes[10] = {
    {"    Maratona tem", "    42 km exatos?", false},
    {"    Goleiro pode", "     fazer gol?", true},
    {" Set de tenis pode", "   acabar 7 a 6?", true},
    {"Brasil ganhou a copa", "      em 2018?", false},
    {"   Expulsao exige", "   amarelo antes?", false},
    {"Peao anda duas casas", "   so no inicio?", true},
    {"  Lance livre vale", "     2 pontos?", false},
    {"     Maratona e", "      corrida?", true},
    {"    Futebol tem", "   11 jogadores?", true},
    {"      Xadrez e", "      esporte?", true}
};

Pergunta matematica[10] = {
{"   Zero e numero", "      natural?", true},
{"        Pi e ", "     racional?", false},
{"     1 e numero", "       primo?", false},
{"      Raiz de 2", "   e irracional?", true},
{"   Todo quadrado", "    e retangulo?", true},
{"   Todo retangulo", "     quadrado?", false},
{"         0!", "      vale 1?", true},
{"    Numero primo", "   pode ser par?", true},
{"      Infinito", "     e numero?", false},
{"     2 elevado a", "     10 e 1024?", true},
};

Pergunta historia[10] = {
{"  Roma veio antes", "     da Grecia?", false},
{"      Napoleao", "    era frances?", true},
{" Brasil foi colonia", "     da Espanha?", false},
{"   Muro de Berlim", "   caiu em 1989?", true},
{"     Egito fica", "     na Africa?", true},
{"   Hitler nasceu", "    na Alemanha?", false},
{"   Segunda Guerra", "   acabou em 1945?", true},
{"   Cleopatra era", " egipcia de origem?" , false},
{"     Brasil teve", "     imperador?", true},
{"Troia e considerada", " cidade historica?", true},
};

Pergunta ciencas[10] = {
{"     Luz e mais ", "  rapida que som?", true},
{"       Sol e", "      planeta?", false},
{"  Agua ferve a 100", " C no nivel do mar?", true},
{"    Eletron tem", "  carga positiva?", false},
{"      DNA fica", "    nas celulas?" , true},
{"  Marte e planeta", "      gasoso?", false},
{"      Humanos", "  possuem 2 rins?", true},
{"   Vacinas causam", "     imunidade?", true},
{"     Virus sao", "      celulas?", false},
{"   Terra gira ao", "   redor do Sol?", true},
};

Pergunta musica[10] = {
{"Piano e instrumento", "     de cordas?", true},
{"    Violino tem", "     6 cordas?", false},
{"     Beethoven", "     era surdo?", true},
{"    Samba nasceu", "     no Brasil?", true},
{"    Clave de Sol", "  fica na 2a linha?", true},
{" Bateria e instru-","   mento de sopro?", false},
{"       Mozart", "     era alemao?", false},
{"   Tom maior tem", "acidentes exigidos?", false},
{"   Opera mistura", "  musica e teatro?", true},
{"Contrabaixo soa mais", " grave que violino?", true},
};


// Joguinho, aqui mostra a categoria do jogo, os pontos iniciais ( que é 0), quantas perguntas tem
// (todos possuem 10 perguntas), as perguntas que foram respondidas, simplificando, é o começo do jogo. 
int categoria = 0;
int pontos = 0;
int totalPerguntas = 10;
int perguntasRespondidas = 0;
int indicePergunta = -1;

bool usadaE[10];
bool usadaG[10];
bool usadaA[10];
bool usadaC[10];
bool usadaGM[10];
bool usadaES[10];
bool usadaMA[10];
bool usadaHI[10];
bool usadaCI[10];
bool usadaMU[10];

// Escolha das categorias, se quereletro. geografia, aleatorio, culinaria e outros.
Pergunta* get_banco()
{
    switch(categoria)
    {
        case 0: return eletro;
        case 1: return geografia;
        case 2: return aleatorio;
        case 3: return culinaria;
        case 4: return games;
        case 5: return esportes;
        case 6: return matematica;
        case 7: return historia;
        case 8: return ciencas;
        case 9: return musica;
    }
    return eletro; //vai ser tipo um loop,quando fica na ultima categoria, ela volta para a primeira (eletro).
}

bool* get_usada()
{
    switch(categoria)
    {
        case 0: return usadaE;
        case 1: return usadaG;
        case 2: return usadaA;
        case 3: return usadaC;
        case 4: return usadaGM;
        case 5: return usadaES;
        case 6: return usadaMA;
        case 7: return usadaHI;
        case 8: return usadaCI;
        case 9: return usadaMU;
    }
    return usadaE;
}

int pegar_pergunta()
{
    bool *u = get_usada(); // A pessoa seleciona sua categoria de jogo

    while(1)
    {
        int i = esp_random() % totalPerguntas; // Quando ela selecionar, vai gerar as perguntas de forma aleatoria, até ir as 10 perguntas
        if(!u[i])
        {
            u[i] = true;
            return i;
        }
    }
}

// Aqui são as mensagens no display no menu
void ui_menu()
{
    lcd_set_cursor(0,0); // na primeira linha do display, vai aparecer essa mensagem
    lcd_print(" Bem-vindo ao quiz!");

    lcd_set_cursor(1,0); // na segunda linha do display, vai aparecer essa mensagem
    lcd_print("Aperte sim e comece.");

    lcd_set_cursor(3,0); // na quarta linha do display, vai aparecer essa mensagem
    lcd_print("  ");  // 3 espaços
    lcd_send(1,1);//coração
    lcd_print("  Boa sorte!  ");
    lcd_send(1,1);
}

// São as mensagens da tela de categoria de temas no display
void ui_select()
{
    lcd_set_cursor(0,0); // primeira linha
    
    lcd_print("Escolha o tema:");

    lcd_set_cursor(1,0);
    lcd_print("~"); // Setinha
    if(categoria == 0) lcd_print(" Eletroel.");
    else if(categoria == 1) lcd_print(" Geografia");
    else if(categoria == 2) lcd_print(" Aleatorio");
    else if(categoria == 3) lcd_print(" Culinaria");
    else if(categoria == 4) lcd_print(" Videogame");
    else if(categoria == 5) lcd_print(" Esportess");
    else if(categoria == 6) lcd_print(" Matematic");
    else if(categoria == 7) lcd_print(" Historiaa");
    else if(categoria == 8) lcd_print(" Cienciass");
    else if(categoria == 9) lcd_print(" Musicasss");

    lcd_set_cursor(2,0); //terceira linha
    lcd_print("         "); // os espaços
    lcd_send(0, 1);// caracter da estrela
    lcd_print("        ");  // mais espaços
    

    lcd_set_cursor(3,0);// quarta linha
    lcd_print("SIM conf / NAO troca"); // Indicando o que o botão "sim" e "não" faz.
}

// Estrutura do quiz na parte das perguntas
void ui_question()
{
    Pergunta *b = get_banco();

    lcd_set_cursor(0,0);
    lcd_print(b[indicePergunta].l1); //Primeira linha de pergunta

    lcd_set_cursor(1,0);
    lcd_print(b[indicePergunta].l2); // Segunda linha de pergunta

    lcd_set_cursor(2,0);


    lcd_set_cursor(3,0);
    lcd_print("SIM=V          NAO=F"); //As opções de respostas
}

// O final do jogo
void ui_final()
{
    char buf[32];

    lcd_set_cursor(0,0);
    snprintf(buf, sizeof(buf), "    Pontos %d/%d", pontos, totalPerguntas); //Mostra quantos pontos vc fez nessa rodada
    lcd_print(buf); //Printa os pontos

    lcd_set_cursor(3,0);
    lcd_print(" Aperte sim e volte");

    lcd_set_cursor(2,0);

    if(pontos >= 6) // Se os pontos forem maior ou igual a 6, o jogador recebe um parabens
        lcd_print("   BOM! MUITO BOM!");
    else
        lcd_print("   Tente de novo"); // se for 5 ou menos recebe um tente novamente
}
// Função principal da aplicação
void app_main()
{
// Exibe uma mensagem no terminal indicando o início do programa
ESP_LOGI(TAG, "START");

// Inicializa os pinos GPIO utilizados no projeto
gpio_init();

// Inicializa o display LCD
lcd_init();

// Define o estado inicial como o menu principal
state = STATE_MENU;

// Limpa os vetores que armazenam as perguntas já utilizadas
memset(usadaE, 0, sizeof(usadaE));
memset(usadaG, 0, sizeof(usadaG));
memset(usadaA, 0, sizeof(usadaA));

// Loop principal
while(1)
  {
    // Verifica se houve mudança de estado
    if(state != last_state)
    {
    // Limpa o LCD ao trocar de tela
    lcd_clear();

    // Atualiza o último estado registrado
    last_state = state;
    }

    // Máquina de estados responsável pela navegação do sistema
    switch(state)
    {
    case STATE_MENU:
    // Exibe a tela de menu
    ui_menu();

                // Seleciona a categoria ao pressionar o botão de confirmação
                if(botao(BOTAO_SIM))
                    state = STATE_SELECT;
                break;

            case STATE_SELECT:
                // Exibe a tela de seleção
                ui_select();

                if(botao(BOTAO_NAO)) // Se clicar no botão de não, é pq ele não selecionou a categoria, ou seja, ele passa para a próxima
                {
                    categoria++; // passa para outra categoria (tava em eletro e foi para geografia)
                    if(categoria > 9) categoria = 0;
                }

             if(botao(BOTAO_SIM)) // Ao pressionar o botão SIM, inicia uma nova partida
{
    // Reinicia a pontuação do jogador
    pontos = 0;

    // Reinicia o contador de perguntas respondidas
    perguntasRespondidas = 0;

    // Limpa os vetores de controle de perguntas já utilizadas
    memset(usadaE, 0, sizeof(usadaE));
    memset(usadaG, 0, sizeof(usadaG));
    memset(usadaA, 0, sizeof(usadaA));
    memset(usadaC, 0, sizeof(usadaC));
    memset(usadaGM, 0, sizeof(usadaGM));
    memset(usadaES, 0, sizeof(usadaES));
    memset(usadaMA, 0, sizeof(usadaMA));
    memset(usadaHI, 0, sizeof(usadaHI));
    memset(usadaCI, 0, sizeof(usadaCI));
    memset(usadaMU, 0, sizeof(usadaMU));

    // Avança para o estado responsável por carregar uma pergunta
    state = STATE_QUESTION;
}
break;

case STATE_QUESTION:
    // Incrementa a quantidade de perguntas já apresentadas ao jogador
    perguntasRespondidas++;

    // Verifica se o limite de perguntas foi atingido
    if(perguntasRespondidas > totalPerguntas)
    {
        // Encerra o jogo e exibe a tela final
        state = STATE_FINAL;
        break;
    }

    // Seleciona uma nova pergunta aleatória da categoria atual
    indicePergunta = pegar_pergunta();

    // Avança para o estado que aguarda a resposta do jogador
    state = STATE_WAIT;
    break;

case STATE_WAIT:
{
    // Exibe a pergunta atual no display
    ui_question();

    // Variável que armazenará a resposta do jogador
    bool resp = false;

    // Indica se alguma resposta foi dada dentro do tempo limite
    bool ok = false;

    // Tempo disponível para responder (80 ciclos de 100 ms = 8 segundos)
    int t = 80;

    // Aguarda a resposta do jogador
    while(t--)
    {
        // Resposta SIM
        if(botao(BOTAO_SIM))
        {
            resp = true;
            ok = true;
            break;
        }

        // Resposta NÃO
        if(botao(BOTAO_NAO))
        {
            resp = false;
            ok = true;
            break;
        }

        // Pequeno atraso para evitar uso excessivo da CPU
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    // Obtém o banco de perguntas da categoria selecionada
    Pergunta *b = get_banco();

    // Verifica se o jogador respondeu dentro do tempo
    if(ok)
    {
        // Compara a resposta do jogador com a resposta correta
        if(resp == b[indicePergunta].resposta)
    {
        pontos++; //Quando acertar a pergunta, o jogador vai ganhando mais pontos
        gpio_set_level(LED_VERDE, 0); // Quando acertar o led verde acende, sinalizando que o jogador acertou a pergunta
    }
    else
    {
        gpio_set_level(LED_VERMELHO, 0); // Se errar a pergunta, o led vermelho acende
    }

    vTaskDelay(pdMS_TO_TICKS(500)); //Tempo que fica acesso

    gpio_set_level(LED_VERDE, 1);// depois desliga
    gpio_set_level(LED_VERMELHO, 1); //dps desliga
}
else
{
    lcd_clear();

    lcd_set_cursor(1,0);
    lcd_print("   TEMPO ESGOTADO"); // Se o jogador demorar pra responder, vai aparecer essa mensagem

    vTaskDelay(pdMS_TO_TICKS(800));
 }

  state = STATE_QUESTION;
                break;
            }

            case STATE_FINAL:
                ui_final();
                if(botao(BOTAO_SIM)) state = STATE_MENU; //Quando clicar no botão sim no final da partida, ele volta para o menu
                break;
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
