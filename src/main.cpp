// aneel_etl - processa a base nacional de interrupcoes de energia da ANEEL
// e gera os indicadores por municipio do Rio de Janeiro usados no painel.
//
// Matheus Barbosa Almeida
//
// Etapas:
//   1. Le o CSV nacional (varios GB) em paralelo: o arquivo e dividido em
//      blocos, cada thread le o seu bloco em streaming e agrega localmente.
//   2. Filtra o estado do RJ (codigo IBGE 33xxxxx) e descarta interrupcoes
//      programadas.
//   3. Soma, por municipio e por dia, as unidades consumidoras afetadas
//      (total e por causas naturais).
//   4. Le o vento dos aeroportos (METAR) e associa cada municipio ao
//      aeroporto mais proximo (formula de haversine).
//   5. Calcula estatisticas (dias de vento forte x dias calmos) e grava JSON.
//   6. Grava tambem a base tratada so do RJ (CSV enxuto, com duracao calculada).
//
// Uso:
//   aneel_etl --csv interrupcoes-energia-eletrica-2026.csv --entrada entrada --saida saida/rj.json [--threads N]

#include "nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;
using relogio = std::chrono::steady_clock;

// ---------------------------------------------------------------- calendario
// Dias do periodo analisado: 2026-01-01 ate 2026-10-31 (ultimo mes publicado).
constexpr int ANO = 2026;
constexpr int NUM_DIAS = 304;
static const int INICIO_MES[13] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334, 365};

// "2026-01-28 09:55:00" -> 27 (indice do dia). Retorna -1 se fora do periodo.
static int indice_dia(std::string_view s) {
    if (s.size() < 10 || s[4] != '-' || s[7] != '-') return -1;
    int ano = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int mes = (s[5] - '0') * 10 + (s[6] - '0');
    int dia = (s[8] - '0') * 10 + (s[9] - '0');
    if (ano != ANO || mes < 1 || mes > 12 || dia < 1 || dia > 31) return -1;
    int i = INICIO_MES[mes - 1] + dia - 1;
    return i < NUM_DIAS ? i : -1;
}

static std::string data_do_indice(int i) {
    int mes = 0;
    while (INICIO_MES[mes + 1] <= i) mes++;
    char b[32];
    std::snprintf(b, sizeof b, "%04d-%02d-%02d", ANO, mes + 1, i - INICIO_MES[mes] + 1);
    return b;
}

// ---------------------------------------------------------------- leitura de CSV
// Separa uma linha "a";"b";"c" em campos, sem copiar (string_view aponta para a linha).
// Trata aspas e aspas duplicadas; campos com aspas internas sao raros nesta base.
static int separar(std::string_view linha, std::string_view* campos, int max_campos, char sep = ';') {
    int n = 0;
    size_t i = 0, tam = linha.size();
    while (i <= tam && n < max_campos) {
        if (i < tam && linha[i] == '"') {
            size_t ini = ++i;
            while (i < tam && !(linha[i] == '"' && (i + 1 >= tam || linha[i + 1] != '"'))) i += (linha[i] == '"') ? 2 : 1;
            campos[n++] = linha.substr(ini, i - ini);
            i++;                                   // fecha aspas
            while (i < tam && linha[i] != sep) i++;
            i++;
        } else {
            size_t ini = i;
            while (i < tam && linha[i] != sep) i++;
            campos[n++] = linha.substr(ini, i - ini);
            i++;
        }
    }
    return n;
}

static std::string_view aparar(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.remove_suffix(1);
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    return s;
}

static long long para_inteiro(std::string_view s) {
    long long v = 0;
    bool neg = false;
    for (char c : s) {
        if (c == '-') neg = true;
        else if (c >= '0' && c <= '9') v = v * 10 + (c - '0');
    }
    return neg ? -v : v;
}

// ---------------------------------------------------------------- agregacao
struct SerieMunicipio {
    std::array<long long, NUM_DIAS> total{};     // unidades afetadas por dia
    std::array<long long, NUM_DIAS> natural{};   // parte com causa natural
    std::unordered_map<std::string, long long> distribuidora;
};

struct Resultado {
    std::unordered_map<int, SerieMunicipio> municipios;
    // registros por distribuidora e dia: distingue "sem interrupcao" de "sem dados publicados"
    std::unordered_map<std::string, std::array<long long, NUM_DIAS>> registros;
    long long linhas = 0, linhas_rj = 0, descartadas_programadas = 0;
    std::string limpo;                           // linhas tratadas do RJ (CSV)
};

// Indices das colunas no cabecalho da ANEEL (formato 2026).
struct Colunas { int municipio = -1, sigla = -1, inicio = -1, fim = -1, tipo = -1, causa = -1, detalhe = -1, qtd = -1, total = 0; };

static Colunas ler_cabecalho(const std::string& linha) {
    std::string_view campos[64];
    Colunas c;
    c.total = separar(linha, campos, 64);
    for (int i = 0; i < c.total; i++) {
        auto n = campos[i];
        if (n == "CodMunicipioIBGE") c.municipio = i;
        else if (n == "SigAgente") c.sigla = i;
        else if (n == "DatInicioInterrupcao") c.inicio = i;
        else if (n == "DatFimInterrupcao") c.fim = i;
        else if (n == "DscFatoGeradorTipo") c.tipo = i;
        else if (n == "DscFatoGeradorCausa") c.causa = i;
        else if (n == "DscFatoGeradorDetalhe") c.detalhe = i;
        else if (n == "QtdConsumidoresAfetados") c.qtd = i;
    }
    return c;
}

// minutos entre "AAAA-MM-DD hh:mm:ss" de inicio e de fim (mesmo ano)
static long long minutos_do_ano(std::string_view s) {
    if (s.size() < 16) return -1;
    int mes = (s[5] - '0') * 10 + (s[6] - '0'), dia = (s[8] - '0') * 10 + (s[9] - '0');
    int h = (s[11] - '0') * 10 + (s[12] - '0'), mi = (s[14] - '0') * 10 + (s[15] - '0');
    if (mes < 1 || mes > 12) return -1;
    return ((long long)(INICIO_MES[mes - 1] + dia - 1) * 24 + h) * 60 + mi;
}

static bool causa_natural(std::string_view causa, std::string_view detalhe) {
    return causa == "Meio Ambiente" || detalhe == "Vento" || detalhe == "Árvore ou vegetação" || detalhe == "Descarga atmosférica";
}

// Processa as linhas entre os bytes [ini, fim) do arquivo. Cada thread chama isto
// com um bloco diferente; o bloco comeca na primeira linha completa apos 'ini'.
static void processar_bloco(const std::string& caminho, uint64_t ini, uint64_t fim, const Colunas& col,
                            const std::unordered_map<int, std::string>& nomes, bool primeiro, Resultado& r) {
    std::ifstream f(caminho, std::ios::binary);
    std::string linha;
    uint64_t pos = ini;
    if (primeiro) {
        f.seekg((std::streamoff)ini);
    } else {
        // recua um byte e descarta ate o fim da linha: se 'ini' cair exatamente no inicio
        // de uma linha, ela e processada aqui; se cair no meio, pertence ao bloco anterior
        f.seekg((std::streamoff)(ini - 1));
        std::getline(f, linha);
        pos = ini - 1 + linha.size() + 1;
    }
    std::string_view campos[64];
    const int precisa = std::max({col.municipio, col.sigla, col.inicio, col.fim, col.tipo, col.causa, col.detalhe, col.qtd}) + 1;
    while (pos < fim && std::getline(f, linha)) {
        pos += linha.size() + 1;
        r.linhas++;
        // filtro rapido antes de separar a linha inteira: o RJ tem codigo IBGE "33xxxxx"
        if (linha.find(";\"33", 0) == std::string::npos) continue;
        if (separar(linha, campos, precisa) < precisa) continue;
        auto mun = campos[col.municipio];
        if (mun.size() != 7 || mun[0] != '3' || mun[1] != '3') continue;
        r.linhas_rj++;
        int id = (int)para_inteiro(mun);
        long long qtd = para_inteiro(campos[col.qtd]);
        bool programada = campos[col.tipo] == "Programada";
        bool natural = causa_natural(campos[col.causa], campos[col.detalhe]);
        auto sigla = aparar(campos[col.sigla]);
        // base tratada do RJ: so as colunas uteis, com nome do municipio e duracao calculada
        long long m0 = minutos_do_ano(campos[col.inicio]), m1 = minutos_do_ano(campos[col.fim]);
        auto nome = nomes.find(id);
        r.limpo.append(mun).append(";").append(nome != nomes.end() ? nome->second : "").append(";").append(sigla).append(";")
               .append(campos[col.inicio]).append(";").append(campos[col.fim]).append(";")
               .append(m0 >= 0 && m1 >= m0 ? std::to_string(m1 - m0) : "").append(";")
               .append(programada ? "programada" : "nao_programada").append(";")
               .append(campos[col.causa]).append(";").append(campos[col.detalhe]).append(";")
               .append(natural ? "1" : "0").append(";").append(std::to_string(qtd)).append("\n");
        if (programada) { r.descartadas_programadas++; continue; }
        int d = indice_dia(campos[col.inicio]);
        if (d < 0) continue;
        auto& s = r.municipios[id];
        s.total[d] += qtd;
        if (natural) s.natural[d] += qtd;
        std::string dist(sigla);
        s.distribuidora[dist] += 1;
        r.registros[dist][d] += 1;
    }
}

static void juntar(Resultado& destino, Resultado& origem) {
    destino.linhas += origem.linhas;
    destino.linhas_rj += origem.linhas_rj;
    destino.descartadas_programadas += origem.descartadas_programadas;
    for (auto& [k, v] : origem.registros)
        for (int i = 0; i < NUM_DIAS; i++) destino.registros[k][i] += v[i];
    for (auto& [id, s] : origem.municipios) {
        auto& d = destino.municipios[id];
        for (int i = 0; i < NUM_DIAS; i++) { d.total[i] += s.total[i]; d.natural[i] += s.natural[i]; }
        for (auto& [k, v] : s.distribuidora) d.distribuidora[k] += v;
    }
}

// ---------------------------------------------------------------- vento (METAR)
struct Estacao {
    std::string codigo, nome;
    double lat = 0, lon = 0;
    std::array<double, NUM_DIAS> vento_max;      // km/h; NaN = sem registro suficiente
};

static const std::map<std::string, std::string> NOMES_AEROPORTOS = {
    {"SBGL", "Galeão"}, {"SBRJ", "Santos Dumont"}, {"SBAF", "Campo dos Afonsos"}, {"SBJR", "Jacarepaguá"},
    {"SBSC", "Santa Cruz"}, {"SBCB", "Cabo Frio"}, {"SBES", "São Pedro da Aldeia"}, {"SBME", "Macaé"}, {"SBCP", "Campos dos Goytacazes"}};

// Arquivo do IEM: station,valid,lon,lat,sknt,gust,wxcodes  (hora local; vento em nos)
static Estacao ler_metar(const fs::path& arq) {
    Estacao e;
    e.codigo = arq.stem().string();
    e.nome = NOMES_AEROPORTOS.count(e.codigo) ? NOMES_AEROPORTOS.at(e.codigo) : e.codigo;
    std::array<double, NUM_DIAS> maximo;
    std::array<int, NUM_DIAS> obs{};
    maximo.fill(0);
    std::ifstream f(arq);
    std::string linha;
    std::getline(f, linha);
    std::string_view c[8];
    while (std::getline(f, linha)) {
        if (separar(linha, c, 8, ',') < 6 || c[4].empty()) continue;
        e.lon = std::stod(std::string(c[2]));
        e.lat = std::stod(std::string(c[3]));
        int d = indice_dia(c[1]);
        if (d < 0) continue;
        double vento = std::stod(std::string(c[4]));
        double rajada = c[5].empty() ? 0 : std::stod(std::string(c[5]));
        maximo[d] = std::max(maximo[d], std::max(vento, rajada) * 1.852);
        obs[d]++;
    }
    for (int i = 0; i < NUM_DIAS; i++) e.vento_max[i] = obs[i] >= 6 ? std::round(maximo[i]) : NAN;  // dia incompleto = sem registro
    return e;
}

static double haversine_km(double la1, double lo1, double la2, double lo2) {
    const double R = 6371.0, rad = 3.14159265358979323846 / 180.0;
    double dla = (la2 - la1) * rad, dlo = (lo2 - lo1) * rad;
    double a = std::sin(dla / 2) * std::sin(dla / 2) + std::cos(la1 * rad) * std::cos(la2 * rad) * std::sin(dlo / 2) * std::sin(dlo / 2);
    return 2 * R * std::asin(std::sqrt(a));
}

// ---------------------------------------------------------------- municipios e chuva
struct Municipio { int id; std::string nome, celula; double lat, lon; };

static std::vector<Municipio> ler_municipios(const fs::path& arq) {
    std::vector<Municipio> v;
    std::ifstream f(arq);
    std::string linha;
    std::getline(f, linha);
    std::string_view c[6];
    while (std::getline(f, linha)) {
        if (separar(linha, c, 6) < 5) continue;
        v.push_back({(int)para_inteiro(c[0]), std::string(c[1]), std::string(aparar(c[4])), std::stod(std::string(c[2])), std::stod(std::string(c[3]))});
    }
    return v;
}

static std::unordered_map<std::string, std::array<double, NUM_DIAS>> ler_chuva(const fs::path& arq) {
    std::unordered_map<std::string, std::array<double, NUM_DIAS>> m;
    std::ifstream f(arq);
    std::string linha;
    std::getline(f, linha);
    std::string_view c[4];
    while (std::getline(f, linha)) {
        if (separar(linha, c, 4) < 3) continue;
        int d = indice_dia(c[1]);
        if (d < 0) continue;
        auto it = m.find(std::string(c[0]));
        if (it == m.end()) { it = m.emplace(std::string(c[0]), std::array<double, NUM_DIAS>{}).first; }
        it->second[d] = std::round(std::stod(std::string(aparar(c[2]))) * 10) / 10;
    }
    return m;
}

// ---------------------------------------------------------------- principal
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    std::string csv, entrada = "entrada", saida = "saida/rj.json";
    unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--csv" && i + 1 < argc) csv = argv[++i];
        else if (a == "--entrada" && i + 1 < argc) entrada = argv[++i];
        else if (a == "--saida" && i + 1 < argc) saida = argv[++i];
        else if (a == "--threads" && i + 1 < argc) threads = std::max(1, std::stoi(argv[++i]));
    }
    if (csv.empty() || !fs::exists(csv)) {
        std::cerr << "Uso: aneel_etl --csv <arquivo da ANEEL> [--entrada pasta] [--saida arquivo.json] [--threads N]\n";
        return 1;
    }

    auto t0 = relogio::now();
    uint64_t tamanho = fs::file_size(csv);
    std::string cabecalho;
    { std::ifstream f(csv, std::ios::binary); std::getline(f, cabecalho); }
    if (!cabecalho.empty() && cabecalho.back() == '\r') cabecalho.pop_back();
    Colunas col = ler_cabecalho(cabecalho);
    if (col.municipio < 0 || col.qtd < 0 || col.inicio < 0) { std::cerr << "Cabecalho inesperado: este programa espera o formato de 2026.\n"; return 1; }

    auto municipios = ler_municipios(fs::path(entrada) / "municipios.csv");
    std::unordered_map<int, std::string> nomes;
    for (auto& m : municipios) nomes[m.id] = m.nome;

    // 1. leitura paralela: divide o arquivo em 'threads' blocos de bytes
    std::vector<Resultado> parciais(threads);
    std::vector<std::thread> pool;
    uint64_t inicio_dados = cabecalho.size() + 2, passo = (tamanho - inicio_dados) / threads + 1;
    for (unsigned t = 0; t < threads; t++) {
        uint64_t ini = inicio_dados + t * passo, fim = std::min(tamanho, ini + passo);
        pool.emplace_back(processar_bloco, std::cref(csv), t == 0 ? inicio_dados : ini, fim, std::cref(col), std::cref(nomes), t == 0, std::ref(parciais[t]));
    }
    for (auto& th : pool) th.join();
    Resultado r;
    for (auto& p : parciais) juntar(r, p);
    // grava a base tratada do RJ na ordem original dos blocos
    fs::path base_rj = fs::path(saida).parent_path() / "interrupcoes_rj_2026.csv";
    fs::create_directories(base_rj.parent_path());
    {
        std::ofstream out(base_rj, std::ios::binary);
        out << "municipio_ibge;municipio;distribuidora;inicio;fim;duracao_min;tipo;causa;detalhe;causa_natural;unidades_afetadas\n";
        for (auto& p : parciais) { out << p.limpo; std::string().swap(p.limpo); }
    }
    double seg_leitura = std::chrono::duration<double>(relogio::now() - t0).count();

    // 2. vento, municipios e chuva
    std::vector<Estacao> estacoes;
    for (auto& a : fs::directory_iterator(fs::path(entrada) / "metar"))
        if (a.path().extension() == ".csv") estacoes.push_back(ler_metar(a.path()));
    auto chuva = ler_chuva(fs::path(entrada) / "chuva_nasa.csv");

    // 3. indicadores por municipio
    json saida_json, jm = json::object(), je = json::object(), dias = json::array();
    for (int i = 0; i < NUM_DIAS; i++) dias.push_back(data_do_indice(i));
    for (auto& e : estacoes) je[e.codigo] = {{"n", e.nome}, {"lat", e.lat}, {"lon", e.lon}};
    for (auto& m : municipios) {
        const Estacao* perto = nullptr;
        double dist = 1e9;
        for (auto& e : estacoes) { double d = haversine_km(m.lat, m.lon, e.lat, e.lon); if (d < dist) { dist = d; perto = &e; } }
        SerieMunicipio vazio;
        auto it = r.municipios.find(m.id);
        const SerieMunicipio& s = it != r.municipios.end() ? it->second : vazio;

        std::string dist_principal;
        long long maior = -1;
        for (auto& [k, c] : s.distribuidora) if (c > maior) { maior = c; dist_principal = k; }
        auto reg = r.registros.find(dist_principal);

        long long tot = 0, nat = 0, soma_forte = 0, soma_calmo = 0;
        int n_forte = 0, n_calmo = 0;
        json uc = json::array(), un = json::array(), ch = json::array(), v = json::array();
        const auto* serie_chuva = chuva.count(m.celula) ? &chuva.at(m.celula) : nullptr;
        for (int i = 0; i < NUM_DIAS; i++) {
            // dia em que a distribuidora nao publicou nenhum registro: sem dados, nao zero
            bool sem_dados = reg == r.registros.end() || reg->second[i] == 0;
            tot += s.total[i]; nat += s.natural[i];
            if (sem_dados) { uc.push_back(nullptr); un.push_back(nullptr); }
            else { uc.push_back(s.total[i]); un.push_back(s.natural[i]); }
            ch.push_back(serie_chuva ? (*serie_chuva)[i] : 0.0);
            double vento = perto->vento_max[i];
            if (std::isnan(vento)) { v.push_back(nullptr); continue; }
            v.push_back((int)vento);
            if (sem_dados) continue;
            if (vento >= 50) { soma_forte += s.total[i]; n_forte++; }
            else if (vento < 30) { soma_calmo += s.total[i]; n_calmo++; }
        }
        jm[std::to_string(m.id)] = {
            {"n", m.nome}, {"st", perto->codigo}, {"km", (int)std::lround(dist)}, {"ag", dist_principal},
            {"tot", tot}, {"nat", nat}, {"uc", uc}, {"un", un}, {"ch", ch}, {"v", v},
            {"forte", n_forte ? json(soma_forte / n_forte) : json(nullptr)},
            {"calmo", n_calmo ? json(soma_calmo / n_calmo) : json(nullptr)}, {"nforte", n_forte}, {"ncalmo", n_calmo}};
    }
    double seg_total = std::chrono::duration<double>(relogio::now() - t0).count();
    saida_json = {{"dias", dias}, {"est", je}, {"mun", jm},
                  {"processamento", {{"linhas_lidas", r.linhas}, {"linhas_rj", r.linhas_rj}, {"programadas_descartadas", r.descartadas_programadas},
                                     {"bytes", tamanho}, {"threads", threads}, {"segundos_leitura", std::round(seg_leitura * 100) / 100},
                                     {"segundos_total", std::round(seg_total * 100) / 100}}}};
    fs::create_directories(fs::path(saida).parent_path());
    std::ofstream(saida) << saida_json.dump();

    std::cout << "arquivo: " << tamanho / 1e9 << " GB, " << r.linhas << " linhas\n"
              << "linhas do RJ: " << r.linhas_rj << " (" << r.descartadas_programadas << " programadas descartadas)\n"
              << "municipios: " << municipios.size() << ", aeroportos: " << estacoes.size() << "\n"
              << "threads: " << threads << "\n"
              << "leitura do CSV: " << seg_leitura << " s (" << (tamanho / 1e6) / seg_leitura << " MB/s)\n"
              << "tempo total: " << seg_total << " s\n"
              << "base tratada do RJ: " << base_rj.string() << " (" << fs::file_size(base_rj) / 1e6 << " MB)\n"
              << "indicadores: " << saida << "\n";
    return 0;
}
