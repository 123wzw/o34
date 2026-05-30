#ifndef VTK_WRITER_H
#define VTK_WRITER_H

#include <string>
#include <vector>
#include <complex>
#include "fem_solver.h"

class VTKWriter {
public:
    static bool writeLegacyVTK(const std::string& filename,
                               const std::vector<Node>& nodes,
                               const std::vector<Element>& elements,
                               const std::vector<std::complex<double>>& e_field,
                               const std::vector<std::complex<double>>& h_field,
                               const SimulationParams& params,
                               int time_step = 0,
                               double time = 0.0);
    
    static bool writeVTKXML(const std::string& filename,
                           const std::vector<Node>& nodes,
                           const std::vector<Element>& elements,
                           const std::vector<std::complex<double>>& e_field,
                           const std::vector<std::complex<double>>& h_field,
                           const SimulationParams& params);
    
private:
    static std::string getVtkCellType(int num_nodes);
    static void writeFieldData(std::ofstream& file,
                              const std::string& field_name,
                              const std::vector<std::complex<double>>& field,
                              int num_nodes);
};

#endif
