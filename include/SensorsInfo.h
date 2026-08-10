#include <string>
#include <winsock2.h>
#include <ws2tcpip.h>


const char *command = "POST /commandwebhandler?webCommand=givemedata&IAM=SERVICE_COLLECTING_DATA_SENSORS HTTP/1.1\r\n";

class SensorsInfo{
public:
    enum class TypeError {CONNECTION = 1, SENDING, RECEIVING, NO_ERROR_SOCKET};
private:
    SOCKET sensor_socket;
    std::string name, ip, port;
    std::string time;
    TypeError type_error;
    int code_error;
    
public:
    SensorsInfo(){sensor_socket = INVALID_SOCKET; type_error = TypeError::NO_ERROR_SOCKET;}
    ~SensorsInfo();
    
    inline void SetName(const char *buffer, int len){name.clear();name.append(buffer, len);}
    inline void SetIp(const char *buffer, int len){ip.clear(); ip.append(buffer, len);}
    inline void SetPort(const char *buffer, int len){port.clear(); port.append(buffer, len);}
    inline void SetError(TypeError type_error_arg, int code_error, std::time_t raw_time);
    void SetSocket(SOCKET sock_arg);
    
    inline const char* GetName(){return name.c_str();}
    inline const char* GetIp(){return ip.c_str();}
    inline const char* GetPort(){return port.c_str();}
    inline TypeError GetTypeError(){return type_error;}
    inline SOCKET GetSocket(){return sensor_socket;}

    std::string GetErrorMessage();
    std::string Request();

private:
    std::string WSAGetErrorMessage();
};


void SensorsInfo::SetError(TypeError type_error_arg, int code_error_arg, std::time_t raw_time)
{
    if(type_error_arg != TypeError::NO_ERROR_SOCKET){
        std::tm* timeInfo = std::localtime(&raw_time);
        
        int dayOfMonth   = timeInfo->tm_mday;      
        int month        = timeInfo->tm_mon + 1;   // Месяц (0-11, поэтому +1)
        int year         = timeInfo->tm_year + 1900;
        
        int hours        = timeInfo->tm_hour;     
        int minutes      = timeInfo->tm_min;       
        int seconds      = timeInfo->tm_sec;    
        
        time = std::to_string(year) + "-" + std::to_string(month) + "-" + std::to_string(dayOfMonth) + " ";
        time += std::to_string(hours) + ":" + std::to_string(minutes) + ":" + std::to_string(seconds) + " ";
    }

    code_error = code_error_arg;
    type_error = type_error_arg;
}

void SensorsInfo::SetSocket(SOCKET sock_arg)
{
    if(sensor_socket != INVALID_SOCKET )
        closesocket(sensor_socket); 
    sensor_socket = sock_arg;
}

std::string SensorsInfo::GetErrorMessage()
{    
    std::string str;
    str.reserve(256);
    str = name + " " + ip + " " + port + ' ';
    str += time;
    if(type_error == TypeError::CONNECTION)
        str += "Connection :";
    else if(type_error == TypeError::SENDING)
        str += "Sending :";
    else {
        str += "Receiving :";
    }
    if(code_error == 0){
        str += "The sensor has shut down correctly\r\n";
    }
    else
        str += (WSAGetErrorMessage());
    
    
    return str;
}


std::string SensorsInfo::WSAGetErrorMessage()
{
    char *buffer = nullptr;
    DWORD size = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_IGNORE_INSERTS,
                nullptr,
                code_error,
                0,
                (LPSTR)&buffer,
                0,
                nullptr
    );
    std::string message;
    if(size){
        message = buffer;
        LocalFree(buffer);
    }
    else
        message = "unknown error";

    return message;
}

std::string SensorsInfo::Request()
{
    std::string request = command + ("Host:"+ (ip)) + "\r\n\r\n";
    return request;
}

SensorsInfo::~SensorsInfo()
{ 
    if(sensor_socket != INVALID_SOCKET)
        closesocket(sensor_socket);
}