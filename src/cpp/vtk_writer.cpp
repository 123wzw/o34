#include <iostream>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "../include/vtk_writer.h"

static double snapToGrid(double val, double tolerance) {
    double scaled = val / tolerance;
    double rounded = std::round(scaled);
    if (std::abs(scaled - rounded) < 0.5) {
        return rounded * tolerance;
    }
    return val;
}

static double computeMeshTolerance(const std::vector<Node>& nodes) {
    if (nodes.size() < 2) return 1e-15;
    
    double min_spacing = std::numeric_limits<double>::max();
    double xmax = nodes[0].x, xmin = nodes[0].x;
    double ymax = nodes[0].y, ymin = nodes[0].y;
    double zmax = nodes[0].z, zmin = nodes[0].z;
    
    for (const auto& node : nodes) {
        xmin = std::min(xmin, node.x); xmax = std::max(xmax, node.x);
        ymin = std::min(ymin, node.y); ymax = std::max(ymax, node.y);
        zmin = std::min(zmin, node.z); zmax = std::max(zmax, node.z);
    }
    
    double domain_size = std::max({xmax - xmin, ymax - ymin, zmax - zmin});
    if (domain_size < 1e-30) return 1e-15;
    
    double est_spacing = domain_size / std::cbrt(nodes.size());
    return est_spacing * 1e-6;
}

static inline bool isFiniteVal(double v) {
    return std::isfinite(v);
}

static inline double safeFieldVal(double v) {
    return isFiniteVal(v) ? v : 0.0;
}

bool VTKWriter::writeLegacyVTK(const std::string& filename,
                               const std::vector<Node>& nodes,
                               const std::vector<Element>& elements,
                               const std::vector<std::complex<double>>& e_field,
                               const std::vector<std::complex<double>>& h_field,
                               const SimulationParams& params,
                               int time_step,
                               double time) {
    std::ofstream file(filename);
    if (!file.is_open()) {
        std::cerr << "[VTK] Cannot open file: " << filename << std::endl;
        return false;
    }
    
    double mesh_tol = computeMeshTolerance(nodes);
    std::cout << "[VTK] Coordinate snap tolerance: " << std::scientific << mesh_tol << std::endl;
    
    std::unordered_map<long long, int> coord_dedup;
    std::vector<int> node_remap(nodes.size());
    int dedup_count = 0;
    
    for (size_t i = 0; i < nodes.size(); ++i) {
        double sx = snapToGrid(nodes[i].x, mesh_tol);
        double sy = snapToGrid(nodes[i].y, mesh_tol);
        double sz = snapToGrid(nodes[i].z, mesh_tol);
        
        long long key = static_cast<long long>(std::round(sx / mesh_tol)) * 1000000007LL
                       + static_cast<long long>(std::round(sy / mesh_tol)) * 10007LL
                       + static_cast<long long>(std::round(sz / mesh_tol));
        
        auto it = coord_dedup.find(key);
        if (it != coord_dedup.end()) {
            node_remap[i] = it->second;
        } else {
            coord_dedup[key] = static_cast<int>(i);
            node_remap[i] = static_cast<int>(i);
        }
    }
    
    file << "# vtk DataFile Version 3.0" << std::endl;
    file << "Metamaterial Electromagnetic Simulation Results" << std::endl;
    file << "ASCII" << std::endl;
    file << std::endl;
    file << "DATASET UNSTRUCTURED_GRID" << std::endl;
    
    file << "POINTS " << nodes.size() << " double" << std::endl;
    for (const auto& node : nodes) {
        double sx = snapToGrid(node.x, mesh_tol);
        double sy = snapToGrid(node.y, mesh_tol);
        double sz = snapToGrid(node.z, mesh_tol);
        file << std::scientific << std::setprecision(15) 
             << sx << " " << sy << " " << sz << std::endl;
    }
    
    int total_cells = 0;
    for (const auto& elem : elements) {
        total_cells += 1 + elem.node_ids.size();
    }
    
    file << std::endl;
    file << "CELLS " << elements.size() << " " << total_cells << std::endl;
    for (const auto& elem : elements) {
        file << elem.node_ids.size();
        for (int node_id : elem.node_ids) {
            file << " " << node_id;
        }
        file << std::endl;
    }
    
    file << std::endl;
    file << "CELL_TYPES " << elements.size() << std::endl;
    for (const auto& elem : elements) {
        file << getVtkCellType(elem.node_ids.size()) << std::endl;
    }
    
    file << std::endl;
    file << "FIELD FieldData 4" << std::endl;
    file << "TIME 1 1 double" << std::endl;
    file << std::scientific << std::setprecision(8) << time << std::endl;
    file << "TIME_STEP 1 1 int" << std::endl;
    file << time_step << std::endl;
    file << "FREQUENCY 1 1 double" << std::endl;
    file << std::scientific << std::setprecision(8) << params.frequency << std::endl;
    file << "WAVELENGTH 1 1 double" << std::endl;
    file << std::scientific << std::setprecision(8) << params.wavelength << std::endl;
    
    file << std::endl;
    file << "POINT_DATA " << nodes.size() << std::endl;
    
    writeFieldData(file, "E_field", e_field, nodes.size());
    writeFieldData(file, "H_field", h_field, nodes.size());
    
    file << std::endl;
    file << "SCALARS E_magnitude double 1" << std::endl;
    file << "LOOKUP_TABLE default" << std::endl;
    for (size_t i = 0; i < nodes.size(); ++i) {
        double ex = safeFieldVal(std::abs(e_field[i * 3 + 0]));
        double ey = safeFieldVal(std::abs(e_field[i * 3 + 1]));
        double ez = safeFieldVal(std::abs(e_field[i * 3 + 2]));
        double mag = std::sqrt(ex*ex + ey*ey + ez*ez);
        file << std::scientific << std::setprecision(15) << safeFieldVal(mag) << std::endl;
    }
    
    file << std::endl;
    file << "SCALARS H_magnitude double 1" << std::endl;
    file << "LOOKUP_TABLE default" << std::endl;
    for (size_t i = 0; i < nodes.size(); ++i) {
        double hx = safeFieldVal(std::abs(h_field[i * 3 + 0]));
        double hy = safeFieldVal(std::abs(h_field[i * 3 + 1]));
        double hz = safeFieldVal(std::abs(h_field[i * 3 + 2]));
        double mag = std::sqrt(hx*hx + hy*hy + hz*hz);
        file << std::scientific << std::setprecision(15) << safeFieldVal(mag) << std::endl;
    }
    
    file.close();
    std::cout << "[VTK] File written: " << filename << std::endl;
    
    return true;
}

bool VTKWriter::writeVTKXML(const std::string& filename,
                           const std::vector<Node>& nodes,
                           const std::vector<Element>& elements,
                           const std::vector<std::complex<double>>& e_field,
                           const std::vector<std::complex<double>>& h_field,
                           const SimulationParams& params) {
    std::ofstream file(filename);
    if (!file.is_open()) {
        std::cerr << "[VTK] Cannot open file: " << filename << std::endl;
        return false;
    }
    
    double mesh_tol = computeMeshTolerance(nodes);
    
    file << "<?xml version=\"1.0\"?>" << std::endl;
    file << "<VTKFile type=\"UnstructuredGrid\" version=\"0.1\" byte_order=\"LittleEndian\">" << std::endl;
    file << "  <UnstructuredGrid>" << std::endl;
    file << "    <Piece NumberOfPoints=\"" << nodes.size() << "\" NumberOfCells=\"" << elements.size() << "\">" << std::endl;
    
    file << "      <PointData Vectors=\"E_field\">" << std::endl;
    file << "        <DataArray type=\"Float64\" Name=\"E_field\" NumberOfComponents=\"3\" format=\"ascii\">" << std::endl;
    for (size_t i = 0; i < nodes.size(); ++i) {
        file << "          " << std::scientific << std::setprecision(15)
             << safeFieldVal(e_field[i * 3 + 0].real()) << " "
             << safeFieldVal(e_field[i * 3 + 1].real()) << " "
             << safeFieldVal(e_field[i * 3 + 2].real()) << std::endl;
    }
    file << "        </DataArray>" << std::endl;
    
    file << "        <DataArray type=\"Float64\" Name=\"E_field_imag\" NumberOfComponents=\"3\" format=\"ascii\">" << std::endl;
    for (size_t i = 0; i < nodes.size(); ++i) {
        file << "          " << std::scientific << std::setprecision(15)
             << safeFieldVal(e_field[i * 3 + 0].imag()) << " "
             << safeFieldVal(e_field[i * 3 + 1].imag()) << " "
             << safeFieldVal(e_field[i * 3 + 2].imag()) << std::endl;
    }
    file << "        </DataArray>" << std::endl;
    
    file << "        <DataArray type=\"Float64\" Name=\"H_field\" NumberOfComponents=\"3\" format=\"ascii\">" << std::endl;
    for (size_t i = 0; i < nodes.size(); ++i) {
        file << "          " << std::scientific << std::setprecision(15)
             << safeFieldVal(h_field[i * 3 + 0].real()) << " "
             << safeFieldVal(h_field[i * 3 + 1].real()) << " "
             << safeFieldVal(h_field[i * 3 + 2].real()) << std::endl;
    }
    file << "        </DataArray>" << std::endl;
    
    file << "        <DataArray type=\"Float64\" Name=\"E_magnitude\" NumberOfComponents=\"1\" format=\"ascii\">" << std::endl;
    for (size_t i = 0; i < nodes.size(); ++i) {
        double ex = safeFieldVal(std::abs(e_field[i * 3 + 0]));
        double ey = safeFieldVal(std::abs(e_field[i * 3 + 1]));
        double ez = safeFieldVal(std::abs(e_field[i * 3 + 2]));
        file << "          " << std::scientific << std::setprecision(15) << safeFieldVal(std::sqrt(ex*ex + ey*ey + ez*ez)) << std::endl;
    }
    file << "        </DataArray>" << std::endl;
    file << "      </PointData>" << std::endl;
    
    file << "      <Points>" << std::endl;
    file << "        <DataArray type=\"Float64\" NumberOfComponents=\"3\" format=\"ascii\">" << std::endl;
    for (const auto& node : nodes) {
        double sx = snapToGrid(node.x, mesh_tol);
        double sy = snapToGrid(node.y, mesh_tol);
        double sz = snapToGrid(node.z, mesh_tol);
        file << "          " << std::scientific << std::setprecision(15)
             << sx << " " << sy << " " << sz << std::endl;
    }
    file << "        </DataArray>" << std::endl;
    file << "      </Points>" << std::endl;
    
    file << "      <Cells>" << std::endl;
    
    int total_conn_size = 0;
    for (const auto& elem : elements) {
        total_conn_size += elem.node_ids.size();
    }
    
    file << "        <DataArray type=\"Int32\" Name=\"connectivity\" format=\"ascii\">" << std::endl;
    file << "          ";
    int count = 0;
    for (const auto& elem : elements) {
        for (int node_id : elem.node_ids) {
            file << node_id << " ";
            if (++count % 10 == 0) file << std::endl << "          ";
        }
    }
    file << std::endl;
    file << "        </DataArray>" << std::endl;
    
    file << "        <DataArray type=\"Int32\" Name=\"offsets\" format=\"ascii\">" << std::endl;
    file << "          ";
    int offset = 0;
    count = 0;
    for (const auto& elem : elements) {
        offset += elem.node_ids.size();
        file << offset << " ";
        if (++count % 10 == 0) file << std::endl << "          ";
    }
    file << std::endl;
    file << "        </DataArray>" << std::endl;
    
    file << "        <DataArray type=\"Int32\" Name=\"types\" format=\"ascii\">" << std::endl;
    file << "          ";
    count = 0;
    for (const auto& elem : elements) {
        file << getVtkCellType(elem.node_ids.size()) << " ";
        if (++count % 10 == 0) file << std::endl << "          ";
    }
    file << std::endl;
    file << "        </DataArray>" << std::endl;
    file << "      </Cells>" << std::endl;
    
    file << "    </Piece>" << std::endl;
    file << "  </UnstructuredGrid>" << std::endl;
    file << "</VTKFile>" << std::endl;
    
    file.close();
    std::cout << "[VTK] XML File written: " << filename << std::endl;
    
    return true;
}

std::string VTKWriter::getVtkCellType(int num_nodes) {
    switch (num_nodes) {
        case 2: return "3";
        case 3: return "5";
        case 4: return "10";
        case 6: return "13";
        case 8: return "12";
        case 10: return "24";
        case 20: return "25";
        default: return "7";
    }
}

void VTKWriter::writeFieldData(std::ofstream& file,
                              const std::string& field_name,
                              const std::vector<std::complex<double>>& field,
                              int num_nodes) {
    file << std::endl;
    file << "VECTORS " << field_name << "_real double" << std::endl;
    for (int i = 0; i < num_nodes; ++i) {
        file << std::scientific << std::setprecision(15)
             << safeFieldVal(field[i * 3 + 0].real()) << " "
             << safeFieldVal(field[i * 3 + 1].real()) << " "
             << safeFieldVal(field[i * 3 + 2].real()) << std::endl;
    }
    
    file << std::endl;
    file << "VECTORS " << field_name << "_imag double" << std::endl;
    for (int i = 0; i < num_nodes; ++i) {
        file << std::scientific << std::setprecision(15)
             << safeFieldVal(field[i * 3 + 0].imag()) << " "
             << safeFieldVal(field[i * 3 + 1].imag()) << " "
             << safeFieldVal(field[i * 3 + 2].imag()) << std::endl;
    }
}
