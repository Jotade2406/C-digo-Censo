/*========================================================================
 * CENSO BOLIVIA 2024 — Procesador de Datos
 * ========================================================================
 * Requerimientos:
 *   1. CSV -> Archivo Binario
 *   2. Indice en memoria (new/delete) + busqueda rapida con seekg()
 *   3. Merge Sort por poblacion total (descendente) -> consola
 *   4. Corte de Control: sumatoria por Depto / Depto+Mun / Depto+Sexo
 *      -> Archivo de texto de salida (UTF-8 con BOM)
 * ========================================================================
 * RESTRICCION: Prohibido <vector> y contenedores STL.
 * Librerias: <iostream> <fstream> <cstring> <cstdlib> <iomanip>
 *======================================================================*/

#include <iostream>
#include <fstream>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#ifdef _WIN32
#  include <windows.h>
#endif

using namespace std;

// ─────────────────────────────────────────────────────────────────
//  ESTRUCTURAS
// ─────────────────────────────────────────────────────────────────

// Registro de tamaño fijo que se escribe en el archivo binario
struct Registro {
    int  num;
    char departamento[64];
    char provincia[80];
    char municipio[128];
    char grupo_edad[16];
    int  total;
    int  hombres;
    int  mujeres;
};

// Entrada del índice en memoria — apunta al offset del registro en disco
struct Entrada {
    int  num;
    long offset;           // posición en bytes dentro del .bin
    char departamento[64];
    char municipio[128];
    int  total;
    int  hombres;
    int  mujeres;
};

// Estructuras auxiliares para agrupación (sin STL)
struct GrupoD  { char dep[64];              long long total;           };
struct GrupoDM { char dep[64]; char mun[128]; long long total;         };
struct GrupoDS { char dep[64]; long long h, m, t;                      };

// ─────────────────────────────────────────────────────────────────
//  UTILIDADES
// ─────────────────────────────────────────────────────────────────

static void scopy(char* dst, const char* src, int max) {
    snprintf(dst, max, "%s", src);
}

static void lineaSep(ostream& o, int n, char c = '-') {
    for (int i = 0; i < n; i++) o << c;
    o << '\n';
}

// Parser CSV con soporte de campos entre comillas y "" escapados
static int parseCsv(const char* linea, char cols[][256], int maxCols) {
    int col = 0, p = 0, cp = 0;
    bool q = false;
    while (linea[p]) {
        char c = linea[p++];
        if (c == '"') {
            if (q && linea[p] == '"') { if (col < maxCols && cp < 255) cols[col][cp++] = '"'; p++; }
            else q = !q;
        } else if (c == ',' && !q) {
            if (col < maxCols) cols[col][cp] = '\0';
            if (col < maxCols - 1) { col++; cp = 0; }
        } else if (c == '\r' || c == '\n') {
            break;
        } else {
            if (col < maxCols && cp < 255) cols[col][cp++] = c;
        }
    }
    if (col < maxCols) cols[col][cp] = '\0';
    return col + 1;
}

// Comparadores para qsort
static int cmpD (const void* a, const void* b) { return strcmp(((GrupoD*)a)->dep,  ((GrupoD*)b)->dep); }
static int cmpDM(const void* a, const void* b) {
    int r = strcmp(((GrupoDM*)a)->dep, ((GrupoDM*)b)->dep);
    return r ? r : strcmp(((GrupoDM*)a)->mun, ((GrupoDM*)b)->mun);
}
static int cmpDS(const void* a, const void* b) { return strcmp(((GrupoDS*)a)->dep, ((GrupoDS*)b)->dep); }

// ─────────────────────────────────────────────────────────────────
//  REQUERIMIENTO 1 + 2: CSV → BINARIO Y CONSTRUCCIÓN DEL ÍNDICE
// ─────────────────────────────────────────────────────────────────

int cargarDatos(const char* csvPath, const char* binPath, Entrada*& idx, int maxReg) {
    ifstream csv(csvPath);
    if (!csv.is_open()) { cerr << "[ERROR] No se pudo abrir: " << csvPath << "\n"; return 0; }
    ofstream bin(binPath, ios::binary);
    if (!bin.is_open()) { cerr << "[ERROR] No se pudo crear: " << binPath << "\n"; return 0; }

    idx = new Entrada[maxReg];
    char linea[512], cols[10][256];
    int  n = 0;

    csv.getline(linea, sizeof(linea));  // saltar encabezado

    while (n < maxReg && csv.getline(linea, sizeof(linea))) {
        if (!linea[0] || linea[0] == '\r') continue;
        if (parseCsv(linea, cols, 10) < 8) continue;

        Registro r;
        memset(&r, 0, sizeof(r));
        r.num     = atoi(cols[0]);
        scopy(r.departamento, cols[1], sizeof(r.departamento));
        scopy(r.provincia,    cols[2], sizeof(r.provincia));
        scopy(r.municipio,    cols[3], sizeof(r.municipio));
        scopy(r.grupo_edad,   cols[4], sizeof(r.grupo_edad));
        r.total   = atoi(cols[5]);
        r.hombres = atoi(cols[6]);
        r.mujeres = atoi(cols[7]);

        idx[n].num    = r.num;
        idx[n].offset = (long)bin.tellp();
        scopy(idx[n].departamento, r.departamento, 64);
        scopy(idx[n].municipio,    r.municipio,   128);
        idx[n].total   = r.total;
        idx[n].hombres = r.hombres;
        idx[n].mujeres = r.mujeres;

        bin.write(reinterpret_cast<const char*>(&r), sizeof(Registro));
        n++;
    }
    return n;
}

// ─────────────────────────────────────────────────────────────────
//  BÚSQUEDA RÁPIDA: binaria por NUM + acceso directo con seekg()
// ─────────────────────────────────────────────────────────────────

int buscarNum(const Entrada* idx, int n, int num) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (idx[mid].num == num) return mid;
        (idx[mid].num < num) ? lo = mid + 1 : hi = mid - 1;
    }
    return -1;
}

void mostrarRegistro(const Entrada* idx, int pos, const char* binPath) {
    ifstream bin(binPath, ios::binary);
    if (!bin.is_open()) { cerr << "Error al abrir binario.\n"; return; }
    bin.seekg(idx[pos].offset);
    Registro r;
    bin.read(reinterpret_cast<char*>(&r), sizeof(Registro));

    cout << "\n  ┌─ REGISTRO #" << r.num << " ────────────────────────────\n"
         << "  │  Departamento : " << r.departamento << "\n"
         << "  │  Provincia    : " << r.provincia    << "\n"
         << "  │  Municipio    : " << r.municipio    << "\n"
         << "  │  Grupo Edad   : " << r.grupo_edad   << "\n"
         << "  │  Total        : " << r.total        << "\n"
         << "  │  Hombres      : " << r.hombres      << "\n"
         << "  │  Mujeres      : " << r.mujeres      << "\n"
         << "  └─────────────────────────────────────────────\n";
}

// ─────────────────────────────────────────────────────────────────
//  REQUERIMIENTO 3: MERGE SORT SOBRE ARREGLO DE PUNTEROS
// ─────────────────────────────────────────────────────────────────

static void mergeArr(Entrada** a, Entrada** tmp, int lo, int mid, int hi) {
    int i = lo, j = mid + 1, k = lo;
    while (i <= mid && j <= hi)
        tmp[k++] = (a[i]->total >= a[j]->total) ? a[i++] : a[j++];
    while (i <= mid) tmp[k++] = a[i++];
    while (j <= hi)  tmp[k++] = a[j++];
    for (int x = lo; x <= hi; x++) a[x] = tmp[x];
}

static void mergeSort(Entrada** a, Entrada** tmp, int lo, int hi) {
    if (lo >= hi) return;
    int mid = lo + (hi - lo) / 2;
    mergeSort(a, tmp, lo, mid);
    mergeSort(a, tmp, mid + 1, hi);
    mergeArr(a, tmp, lo, mid, hi);
}

void sortYListar(Entrada* idx, int n) {
    Entrada** p   = new Entrada*[n];
    Entrada** tmp = new Entrada*[n];
    for (int i = 0; i < n; i++) p[i] = &idx[i];
    mergeSort(p, tmp, 0, n - 1);

    cout << "\n";
    lineaSep(cout, 98, '=');
    cout << "  MERGE SORT — POBLACION TOTAL DESCENDENTE\n";
    lineaSep(cout, 98, '=');
    cout << left  << setw(6)  << "NUM"
         << setw(16) << "DEPARTAMENTO"
         << setw(42) << "MUNICIPIO"
         << right << setw(12) << "TOTAL"
         << setw(11) << "HOMBRES"
         << setw(11) << "MUJERES" << "\n";
    lineaSep(cout, 98);

    for (int i = 0; i < n; i++) {
        char dep[16] = {}, mun[42] = {};
        snprintf(dep, sizeof(dep), "%s", p[i]->departamento);
        snprintf(mun, sizeof(mun), "%s", p[i]->municipio);
        cout << left  << setw(6)  << p[i]->num
             << setw(16) << dep
             << setw(42) << mun
             << right << setw(12) << p[i]->total
             << setw(11) << p[i]->hombres
             << setw(11) << p[i]->mujeres << "\n";
    }
    lineaSep(cout, 98);
    cout << "  Total registros listados: " << n << "\n";

    delete[] p;
    delete[] tmp;
}

// ─────────────────────────────────────────────────────────────────
//  REQUERIMIENTO 4: CORTE DE CONTROL — SUMATORIAS → ARCHIVO .TXT
// ─────────────────────────────────────────────────────────────────

void generarReporte(const Entrada* idx, int n, const char* outPath) {
    // Arreglos de trabajo para cada agrupación
    GrupoD*  gD  = new GrupoD[n];
    GrupoDM* gDM = new GrupoDM[n];
    GrupoDS* gDS = new GrupoDS[n];

    for (int i = 0; i < n; i++) {
        scopy(gD[i].dep, idx[i].departamento, 64);
        gD[i].total = idx[i].total;

        scopy(gDM[i].dep, idx[i].departamento, 64);
        scopy(gDM[i].mun, idx[i].municipio,   128);
        gDM[i].total = idx[i].total;

        scopy(gDS[i].dep, idx[i].departamento, 64);
        gDS[i].h = idx[i].hombres;
        gDS[i].m = idx[i].mujeres;
        gDS[i].t = idx[i].total;
    }

    qsort(gD,  n, sizeof(GrupoD),  cmpD);
    qsort(gDM, n, sizeof(GrupoDM), cmpDM);
    qsort(gDS, n, sizeof(GrupoDS), cmpDS);

    ofstream f(outPath, ios::binary);
    if (!f.is_open()) { cerr << "[ERROR] No se pudo crear: " << outPath << "\n"; goto fin; }

    // BOM UTF-8 para compatibilidad con editores de Windows
    { const unsigned char bom[] = {0xEF, 0xBB, 0xBF}; f.write((const char*)bom, 3); }

    f << "================================================================\n"
      << "  REPORTE DE POBLACION — CENSO BOLIVIA 2024\n"
      << "================================================================\n\n";

    // ── A) Por DEPARTAMENTO ──────────────────────────────────────
    f << "  A) POBLACION TOTAL POR DEPARTAMENTO\n";
    lineaSep(f, 44);
    f << left << setw(28) << "DEPARTAMENTO" << right << setw(16) << "POBLACION" << "\n";
    lineaSep(f, 44);
    {
        char cur[64] = ""; long long acc = 0, gran = 0;
        for (int i = 0; i < n; i++) {
            if (strcmp(cur, gD[i].dep)) {
                if (cur[0]) { f << left << setw(28) << cur << right << setw(16) << acc << "\n"; gran += acc; }
                scopy(cur, gD[i].dep, 64); acc = 0;
            }
            acc += gD[i].total;
        }
        if (cur[0]) { f << left << setw(28) << cur << right << setw(16) << acc << "\n"; gran += acc; }
        lineaSep(f, 44);
        f << left << setw(28) << "TOTAL NACIONAL" << right << setw(16) << gran << "\n\n";
    }

    // ── B) Por DEPARTAMENTO + MUNICIPIO ─────────────────────────
    f << "  B) POBLACION POR DEPARTAMENTO Y MUNICIPIO\n";
    lineaSep(f, 78);
    f << left << setw(18) << "DEPARTAMENTO" << setw(46) << "MUNICIPIO" << right << setw(14) << "POBLACION" << "\n";
    lineaSep(f, 78);
    {
        char curD[64] = "", curM[128] = "";
        long long accM = 0, subD = 0;
        for (int i = 0; i < n; i++) {
            bool cd = strcmp(curD, gDM[i].dep) != 0;
            bool cm = cd || strcmp(curM, gDM[i].mun) != 0;
            if (cm) {
                if (curM[0]) {
                    char d[18] = {}, m[46] = {};
                    snprintf(d, sizeof(d), "%s", curD);
                    snprintf(m, sizeof(m), "%s", curM);
                    f << left << setw(18) << d << setw(46) << m << right << setw(14) << accM << "\n";
                    subD += accM;
                }
                if (cd && curD[0]) {
                    f << "  >> Subtotal " << curD << ": " << subD << "\n";
                    lineaSep(f, 78);
                    subD = 0;
                }
                scopy(curD, gDM[i].dep, 64);
                scopy(curM, gDM[i].mun, 128);
                accM = 0;
            }
            accM += gDM[i].total;
        }
        if (curM[0]) {
            char d[18] = {}, m[46] = {};
            snprintf(d, sizeof(d), "%s", curD);
            snprintf(m, sizeof(m), "%s", curM);
            f << left << setw(18) << d << setw(46) << m << right << setw(14) << accM << "\n";
            subD += accM;
            f << "  >> Subtotal " << curD << ": " << subD << "\n";
            lineaSep(f, 78);
        }
        f << "\n";
    }

    // ── C) Por DEPARTAMENTO + SEXO ──────────────────────────────
    f << "  C) POBLACION POR DEPARTAMENTO Y SEXO\n";
    lineaSep(f, 64);
    f << left << setw(22) << "DEPARTAMENTO"
      << right << setw(14) << "HOMBRES" << setw(14) << "MUJERES" << setw(14) << "TOTAL" << "\n";
    lineaSep(f, 64);
    {
        char cur[64] = ""; long long ah = 0, am = 0, at = 0, th = 0, tm = 0, tt = 0;
        for (int i = 0; i < n; i++) {
            if (strcmp(cur, gDS[i].dep)) {
                if (cur[0]) {
                    f << left << setw(22) << cur
                      << right << setw(14) << ah << setw(14) << am << setw(14) << at << "\n";
                    th += ah; tm += am; tt += at;
                }
                scopy(cur, gDS[i].dep, 64); ah = am = at = 0;
            }
            ah += gDS[i].h; am += gDS[i].m; at += gDS[i].t;
        }
        if (cur[0]) {
            f << left << setw(22) << cur
              << right << setw(14) << ah << setw(14) << am << setw(14) << at << "\n";
            th += ah; tm += am; tt += at;
        }
        lineaSep(f, 64);
        f << left << setw(22) << "TOTAL NACIONAL"
          << right << setw(14) << th << setw(14) << tm << setw(14) << tt << "\n";
    }

    f.close();
    cout << "  [OK] Reporte guardado: " << outPath << "\n";

fin:
    delete[] gD; delete[] gDM; delete[] gDS;
}

// ─────────────────────────────────────────────────────────────────
//  MAIN
// ─────────────────────────────────────────────────────────────────

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    const char* CSV = "censo2024.csv";
    const char* BIN = "censo2024.bin";
    const char* RPT = "reporte_censo2024.txt";
    const int   MAX = 1200;

    lineaSep(cout, 62, '=');
    cout << "  PROCESADOR CENSO BOLIVIA 2024\n"
         << "  Estructuras de Datos | Arreglos dinamicos | Merge Sort\n";
    lineaSep(cout, 62, '=');
    cout << "\n";

    // ── PASO 1 + 2: CSV → Binario + Índice ──────────────────────
    cout << "[1/4] CSV -> binario | construyendo indice...\n";
    Entrada* idx = nullptr;
    int n = cargarDatos(CSV, BIN, idx, MAX);
    if (n == 0) { cerr << "Error critico: sin datos.\n"; return 1; }
    cout << "  [OK] " << n << " registros | indice: " << n << " entradas | "
         << "binario: " << (n * (int)sizeof(Registro)) << " bytes\n\n";

    // ── PASO 2: Búsqueda interactiva ─────────────────────────────
    cout << "[2/4] Busqueda rapida por indice (seekg).\n"
         << "      Ingrese NUM de registro (0 para continuar): ";
    int q;
    while (cin >> q && q != 0) {
        int pos = buscarNum(idx, n, q);
        if (pos >= 0) mostrarRegistro(idx, pos, BIN);
        else cout << "  Registro #" << q << " no encontrado.\n";
        cout << "      Ingrese NUM (0 para continuar): ";
    }

    // ── PASO 3: Merge Sort + Listado ─────────────────────────────
    cout << "\n[3/4] Aplicando Merge Sort (poblacion desc.)...\n";
    sortYListar(idx, n);

    // ── PASO 4: Corte de Control → Archivo TXT ───────────────────
    cout << "\n[4/4] Generando reporte de sumatorias...\n";
    generarReporte(idx, n, RPT);

    lineaSep(cout, 62, '=');
    cout << "  PROCESO COMPLETADO\n"
         << "  Archivos: " << BIN << " | " << RPT << "\n";
    lineaSep(cout, 62, '=');

    delete[] idx;
    return 0;
}
