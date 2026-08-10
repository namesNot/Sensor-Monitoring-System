extern "C"{
    #include "sqlite3.h"
}
#include <cstdlib>
#include <vector>
#include <atomic>
#include "json.hpp"

#include "ErrorInfo.h"

using json = nlohmann::json;

class SensorsDB{
    const char *name;
    unsigned int number_backup_files;
    sqlite3 *db;
    sqlite3_stmt *stmt_insert_data; 
    sqlite3_stmt *stmt_get_humidity_n_values, *stmt_get_humidity_last_24_hours, *stmt_get_humidity_last_7_days, *stmt_get_humidity_last_30_days;
    sqlite3_stmt *stmt_get_temperature_n_values, *stmt_get_temperature_last_24_hours, *stmt_get_temperature_last_7_days, *stmt_get_temperature_last_30_days;

    //Запросы для каждого периода для влажности
    const char* Humidity_100_values = "SELECT HUMIDITY, INSERTION_DATETIME ""FROM SENSORS_DATA_WITH_DATE WHERE NAME=? ORDER BY INSERTION_DATETIME ASC LIMIT 100";
    const char* Humidity_the_last_24_hours = "SELECT HUMIDITY, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? AND INSERTION_DATETIME >= datetime('now', '-24 hours') ORDER BY INSERTION_DATETIME ASC";
    const char* Humidity_the_last_7_days = "SELECT HUMIDITY, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? AND INSERTION_DATETIME >= datetime('now', '-7 days') ORDER BY INSERTION_DATETIME ASC";
    const char* Humidity_the_last_30_days = "SELECT HUMIDITY, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? AND INSERTION_DATETIME >= datetime('now', '-30 days') ORDER BY INSERTION_DATETIME ASC";
    //Запросы для каждого периода для температуры
    const char* Temperature_100_values = "SELECT TEMPERATURE, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? ORDER BY INSERTION_DATETIME ASC LIMIT 100";
    const char* Temperature_the_last_24_hours = "SELECT TEMPERATURE, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? AND INSERTION_DATETIME >= datetime('now', '-24 hours') ORDER BY INSERTION_DATETIME ASC";
    const char* Temperature_the_last_7_days = "SELECT TEMPERATURE, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? AND INSERTION_DATETIME >= datetime('now', '-7 days') ORDER BY INSERTION_DATETIME ASC";
    const char* Temperature_the_last_30_days = "SELECT TEMPERATURE, INSERTION_DATETIME FROM SENSORS_DATA_WITH_DATE WHERE NAME=? AND INSERTION_DATETIME >= datetime('now', '-30 days') ORDER BY INSERTION_DATETIME ASC";

public:
    SensorsDB();
    ~SensorsDB();

    inline int OpenDB();
    inline const char *GetError(){std::string ss = std::string(sqlite3_errmsg(db)) + "\r\n"; return ss.c_str();}
    //inline sqlite3* GetDatabasePtr(){return db;}  

    
    bool InsertData(const char *name, const char *temp, const char *humidity);
    bool GetTemperature(const char *name, std::string &text, std::string &period);
    bool GetHumidity(const char *name, std::string &text, std::string &period);

    bool GetLifetimeDatabase(int &number_day);
    void UploadDatabaseToFile(HANDLE hLogFile, HANDLE hEventLog, std::atomic<bool> &StopServer, ErrorInfo &error);

private:
    void DefiningRequestForHumidityByPeriod(const char* &query, sqlite3_stmt* &stmt, std::string &period);
    void DefiningRequestForTemperatureByPeriod(const char* &query, sqlite3_stmt* &stmt, std::string &period);
    bool ClearDB();
};

bool SensorsDB::ClearDB()
{
    int result = 0;
    char *err_msg = nullptr;

    result = sqlite3_exec(db,
            "DELETE "
            "FROM SENSORS_DATA_WITH_DATE "
            ,
            nullptr,
            nullptr,
            &err_msg
        );

    //выделили память под ошибку в sqlite3_exec, теперь удаляем
    if(result != SQLITE_OK)
        return false;

    result = sqlite3_exec(db,
        "DELETE FROM sqlite_sequence "
        "WHERE name='SENSORS_DATA_WITH_DATE' ",
        nullptr,
        nullptr,
        &err_msg
    );

    //выделили память под ошибку в sqlite3_exec, теперь удаляем
    if(result != SQLITE_OK)
        return false;

    return true;
}

int SensorsDB::OpenDB()
{
    int res = sqlite3_open_v2(name, &db, SQLITE_OPEN_READWRITE, NULL);
    if(res == SQLITE_OK){
        //устанавливаем ожидание для ожидания освобождения БД, если нужно выполнить какую то операцию, а БД занята
        sqlite3_busy_timeout(db, 3000); 
        sqlite3_exec(db, "PRAGMA journal_mode=WAL;", nullptr, nullptr, nullptr);
    }
    return res;
}

void SensorsDB::UploadDatabaseToFile(HANDLE hLogFile, HANDLE hEventLog, std::atomic<bool> &StopServer, ErrorInfo &error)
{
    std::string template_filename = "BackUp.txt";
    sqlite3_stmt *stmt_select= nullptr;
    std::string buffer;
    
    buffer.reserve(3000500);

    puts("Start upload");

    HANDLE hFile = CreateFileA(template_filename.c_str(), GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,0);
    if(hFile == INVALID_HANDLE_VALUE){
        error.SetErrorWinApi(GetLastError(), template_filename.c_str());
        error.LogApplicationError(hLogFile, hEventLog);
        StopServer = true;
        return ;
    }

    //Создаем новый объект управления БД
    sqlite3 *db_read;
    int res = sqlite3_open_v2(name, &db_read, SQLITE_OPEN_READONLY, NULL);
    if(res != SQLITE_OK){
        error.SetErrorDB(GetError());
        error.LogApplicationError(hLogFile, hEventLog);
        StopServer = true;
        return ;
    }
    
    //готовим запрос
    int result = sqlite3_prepare_v2(db_read,
            "SELECT *"
            "FROM SENSORS_DATA_WITH_DATE",
            -1,
            &stmt_select,
            nullptr
        );
    
    if(result != SQLITE_OK){
        error.SetErrorDB(GetError());
        error.LogApplicationError(hLogFile, hEventLog);
        StopServer = true;
        return ;
    }


    struct SensorData{ //необходима чтобы получить текст данных из кадой строки БД
        std::string name, temperature, humidity, date;
    };
    SensorData obj;

    bool was_write = false;
    //выполнение запроса
    while((result = sqlite3_step(stmt_select)) == SQLITE_ROW){
        was_write = false;
        obj.name = (const char*)sqlite3_column_text(stmt_select, 0);
        obj.temperature = (const char*)sqlite3_column_text(stmt_select, 1);
        obj.humidity = (const char*)sqlite3_column_text(stmt_select, 2);
        obj.date = (const char*)sqlite3_column_text(stmt_select, 3);

        buffer += obj.name + " " + obj.temperature + " " + obj.humidity + " " + obj.date + "\r\n";
        //записываем данные по порциям 
        if(buffer.size() > 3000000){
                if(WriteFile(hFile, buffer.c_str(), buffer.length(), NULL, NULL) == false){
                    error.SetErrorWinApi(GetLastError(), "Writing to a BackUp file");
                    error.LogApplicationError(hLogFile, hEventLog);
                    StopServer = true;
                    return ;
                }
                buffer.clear();
                was_write = true;

        }
        
    }
    
    if(result != SQLITE_DONE){
        sqlite3_finalize(stmt_select);
        stmt_select = nullptr;
        error.SetErrorDB(GetError());
        error.LogApplicationError(hLogFile, hEventLog);
        StopServer = true;
        return ;
    }

    if(!was_write){
        if(WriteFile(hFile, buffer.c_str(), buffer.length(), NULL, NULL) == false){
            error.SetErrorWinApi(GetLastError(), "Writing to a BackUp file");
            error.LogApplicationError(hLogFile, hEventLog);
            StopServer = true;
            return ;
        }
    }
    
    if(ClearDB() == false){
        error.SetErrorDB(GetError());
        error.LogApplicationError(hLogFile, hEventLog);
        StopServer = true;
        return ;
    }

    CloseHandle(hFile);

    sqlite3_finalize(stmt_select);
    stmt_select = nullptr;
    sqlite3_close_v2(db_read);
    puts("End upload");

    return ;
}

bool SensorsDB::GetLifetimeDatabase(int &number_day)
{
    int result = 0;
    sqlite3_stmt* stmt = nullptr;

    // Запрос на получение количества полных календарных дней между самой ранней и самой поздней датой записи
    result = sqlite3_prepare_v2(db,
            "SELECT "
            "CAST(julianday(MAX(INSERTION_DATETIME)) - julianday(MIN(INSERTION_DATETIME)) AS INTEGER) AS days_diff "
            "FROM SENSORS_DATA_WITH_DATE",
            -1,
            &stmt,
            nullptr
        );
    if(result != SQLITE_OK)
        return false;

    //Получение одной и единственной строки
    if(sqlite3_step(stmt) == SQLITE_ROW)
        number_day = sqlite3_column_int(stmt, 0);
    
    if(sqlite3_step(stmt) != SQLITE_DONE){
        sqlite3_finalize(stmt);
        stmt = nullptr;
        return false;
    }
    
    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);
    sqlite3_finalize(stmt);

    return true;
    
}

SensorsDB::SensorsDB()
{
    name = "database.sqlite.txt"; 
    number_backup_files = 0;
    db = nullptr;  
    stmt_insert_data = nullptr;
    stmt_get_temperature_n_values = stmt_get_temperature_last_24_hours = stmt_get_temperature_last_7_days = stmt_get_temperature_last_30_days = nullptr;
    stmt_get_humidity_n_values = stmt_get_humidity_last_24_hours = stmt_get_humidity_last_7_days = stmt_get_humidity_last_30_days = nullptr;
}

SensorsDB::~SensorsDB()
{
    sqlite3_finalize(stmt_insert_data); 
    
    sqlite3_finalize(stmt_get_temperature_n_values); 
    sqlite3_finalize(stmt_get_temperature_last_24_hours);
    sqlite3_finalize(stmt_get_temperature_last_7_days);
    sqlite3_finalize(stmt_get_temperature_last_30_days);

    sqlite3_finalize(stmt_get_humidity_n_values); 
    sqlite3_finalize(stmt_get_humidity_last_24_hours);
    sqlite3_finalize(stmt_get_humidity_last_7_days);
    sqlite3_finalize(stmt_get_humidity_last_30_days); 

    sqlite3_close_v2(db);
}

void SensorsDB::DefiningRequestForHumidityByPeriod(const char* &query, sqlite3_stmt* &stmt, std::string &period)
{
    if(period == "100v"){
        query = Humidity_100_values;
        stmt = stmt_get_humidity_n_values;
    }
    else if(period == "24h"){
        query = Humidity_the_last_24_hours;
        stmt = stmt_get_humidity_last_24_hours;
    }
    else if(period == "7d"){
        query = Humidity_the_last_7_days;
        stmt = stmt_get_humidity_last_7_days;
    }
    else if(period == "30d"){
        query = Humidity_the_last_30_days;
        stmt = stmt_get_humidity_last_30_days;
    }
}

void SensorsDB::DefiningRequestForTemperatureByPeriod(const char* &query, sqlite3_stmt* &stmt, std::string &period)
{
    if(period == "100v"){
        query = Temperature_100_values;
        stmt = stmt_get_temperature_n_values;
    }
    else if(period == "24h"){
        query = Temperature_the_last_24_hours;
        stmt = stmt_get_temperature_last_24_hours;
    }
    else if(period == "7d"){
        query = Temperature_the_last_7_days;
        stmt = stmt_get_temperature_last_7_days;
    }
    else if(period == "30d"){
        query = Temperature_the_last_30_days;
        stmt = stmt_get_temperature_last_30_days;
    }
}

bool SensorsDB::GetHumidity(const char *name, std::string &text, std::string &period){
    int result = 0;
    const char* query = nullptr;
    sqlite3_stmt* stmt;
    json data;
    data["humidity"] = json::array();
    data["time"] = json::array();

    DefiningRequestForHumidityByPeriod(query, stmt, period);

    // первое создание шаблона запроса
    if(stmt == nullptr){
        result = sqlite3_prepare_v2(db,
                query,
                -1,
                &stmt,
                nullptr
            );
        if(result != SQLITE_OK)
            return false;
    }
    
    result = sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    if(result != SQLITE_OK){
        sqlite3_finalize(stmt);
        return false;
    }

    //выполнение запроса
    while((result = sqlite3_step(stmt)) == SQLITE_ROW){
        data["humidity"].push_back(sqlite3_column_double(stmt, 0)); //temp
        data["time"].push_back((const char*)sqlite3_column_text(stmt, 1)); //time
    }
    if(result != SQLITE_DONE){
        sqlite3_finalize(stmt);
        stmt = nullptr;
        return false;
    }
    text = data.dump(); 
    
    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);

    return true;
}

bool SensorsDB::GetTemperature(const char *name, std::string &text, std::string &period){
    int result = 0;
    const char* query = nullptr;
    sqlite3_stmt* stmt;
    json data;
    data["temperature"] = json::array();
    data["time"] = json::array();

    DefiningRequestForTemperatureByPeriod(query, stmt, period);

    // первое создание шаблона запроса
    if(stmt == nullptr){
        result = sqlite3_prepare_v2(db,
                query,
                -1,
                &stmt,
                nullptr);
        if(result != SQLITE_OK)
            return false;
    }
    
    result = sqlite3_bind_text(stmt, 1, name, -1, SQLITE_STATIC);
    if(result != SQLITE_OK){
        sqlite3_finalize(stmt);
        stmt = nullptr;
        return false;
    }

    //выполнение запроса
    while((result = sqlite3_step(stmt)) == SQLITE_ROW){
        data["temperature"].push_back(sqlite3_column_double(stmt, 0)); //temp
        data["time"].push_back((const char*)sqlite3_column_text(stmt, 1)); //time
    }
    if(result != SQLITE_DONE){
        sqlite3_finalize(stmt);
        stmt = nullptr;
        return false;
    }

    text = data.dump(); 
    
    sqlite3_reset(stmt);
    sqlite3_clear_bindings(stmt);

    return true;
}

bool SensorsDB::InsertData(const char *name, const char *temp, const char *humidity)
{
    int result = 0;

    // первое создание шаблона запроса
    if(stmt_insert_data == nullptr){
        result = sqlite3_prepare_v2(db,
                "INSERT INTO SENSORS_DATA_WITH_DATE(NAME, TEMPERATURE, HUMIDITY, INSERTION_DATETIME) VALUES(?, ?, ?, datetime('now'))",
                -1,
                &stmt_insert_data,
                nullptr);
        if(result != SQLITE_OK)
            return false;
    }
    // установка NAME=name
    result = sqlite3_bind_text(stmt_insert_data, 1, name, -1, SQLITE_STATIC);
    if(result != SQLITE_OK){
        sqlite3_finalize(stmt_insert_data);
        stmt_insert_data = nullptr;
        return false;
    }

    // установка TEMPERATURE=temp
    result = sqlite3_bind_double(stmt_insert_data, 2, strtod(temp, NULL));
    if(result != SQLITE_OK){
        sqlite3_finalize(stmt_insert_data);
        stmt_insert_data = nullptr;
        return false;
    }

    // установка HUMIDITY=humidity
    result = sqlite3_bind_double(stmt_insert_data, 3, strtod(humidity, nullptr));
    if(result != SQLITE_OK){
        sqlite3_finalize(stmt_insert_data);
        stmt_insert_data = nullptr;
        return false;
    }

    //выполнение запроса
    result = sqlite3_step(stmt_insert_data);
    if(result != SQLITE_DONE){
        sqlite3_finalize(stmt_insert_data);
        stmt_insert_data = nullptr;
        return false;
    }

    sqlite3_reset(stmt_insert_data);
    sqlite3_clear_bindings(stmt_insert_data);
    
    return true;
}

