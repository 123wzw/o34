function [nodes, elements, materials] = generate_mesh(geometry_type, params)
    if nargin < 1
        geometry_type = 'structured';
    end
    if nargin < 2
        params = struct();
    end
    
    fprintf('[MATLAB] Generating %s mesh...\n', geometry_type);
    
    switch geometry_type
        case 'structured'
            [nodes, elements, materials] = generate_structured_grid(params);
        case 'metamaterial_srr'
            [nodes, elements, materials] = generate_metamaterial_srr(params);
        case 'photonic_crystal'
            [nodes, elements, materials] = generate_photonic_crystal(params);
        case 'custom'
            [nodes, elements, materials] = load_custom_mesh(params);
        otherwise
            error('Unknown geometry type: %s', geometry_type);
    end
    
    nodes = validate_and_fix_mesh(nodes, elements);
    
    fprintf('[MATLAB] Mesh generated: %d nodes, %d elements\n', size(nodes, 1), size(elements, 1));
end

function nodes = validate_and_fix_mesh(nodes, elements)
    if isempty(nodes) || isempty(elements)
        return;
    end
    
    has_nan = any(isnan(nodes(:))) || any(isnan(elements(:)));
    has_inf = any(isinf(nodes(:))) || any(isinf(elements(:)));
    if has_nan || has_inf
        error('[MATLAB] NaN or Inf detected in mesh data - cannot proceed');
    end
    
    min_coords = min(nodes);
    max_coords = max(nodes);
    domain_size = max_coords - min_coords;
    if any(domain_size <= 0)
        error('[MATLAB] Degenerate mesh: zero domain extent');
    end
    
    num_nodes = size(nodes, 1);
    invalid_elems = elements(:, 3:end) < 0 | elements(:, 3:end) >= num_nodes;
    if any(invalid_elems(:))
        error('[MATLAB] Invalid node references found in elements');
    end
    
    snap_tol = min(domain_size(domain_size > 0)) * 1e-8;
    for d = 1:3
        if domain_size(d) > 0
            rounded = round(nodes(:, d) / snap_tol) * snap_tol;
            nodes(:, d) = rounded;
        end
    end
    
    fprintf('[MATLAB] Mesh validation passed, snap tolerance: %.2e\n', snap_tol);
end

function [nodes, elements, materials] = generate_structured_grid(params)
    nx = getfield_default(params, 'grid_size_x', 10);
    ny = getfield_default(params, 'grid_size_y', 10);
    nz = getfield_default(params, 'grid_size_z', 10);
    dx = getfield_default(params, 'cell_size', 0.01);
    dy = getfield_default(params, 'cell_size_y', dx);
    dz = getfield_default(params, 'cell_size_z', dx);
    center_hole = getfield_default(params, 'center_hole', false);
    
    total_nodes = nx * ny * nz;
    total_elems = (nx-1) * (ny-1) * (nz-1);
    nodes = zeros(total_nodes, 3);
    elements = zeros(total_elems, 9);
    
    node_id = 0;
    node_map = zeros(nx, ny, nz);
    
    for k = 1:nz
        for j = 1:ny
            for i = 1:nx
                x = (i - 1) * dx;
                y = (j - 1) * dy;
                z = (k - 1) * dz;
                
                if center_hole
                    cx = (nx - 1) * dx / 2;
                    cy = (ny - 1) * dy / 2;
                    cz = (nz - 1) * dz / 2;
                    r = dx * 2;
                    if sqrt((x - cx)^2 + (y - cy)^2 + (z - cz)^2) < r
                        node_map(i, j, k) = -1;
                        continue;
                    end
                end
                
                node_id = node_id + 1;
                node_map(i, j, k) = node_id;
                nodes(node_id, :) = [x, y, z];
            end
        end
    end
    
    nodes = nodes(1:node_id, :);
    
    elem_id = 0;
    for k = 1:nz-1
        for j = 1:ny-1
            for i = 1:nx-1
                n0 = node_map(i, j, k);
                n1 = node_map(i+1, j, k);
                n2 = node_map(i, j+1, k);
                n3 = node_map(i+1, j+1, k);
                n4 = node_map(i, j, k+1);
                n5 = node_map(i+1, j, k+1);
                n6 = node_map(i, j+1, k+1);
                n7 = node_map(i+1, j+1, k+1);
                
                if n0 > 0 && n1 > 0 && n2 > 0 && n3 > 0 && n4 > 0 && n5 > 0 && n6 > 0 && n7 > 0
                    elem_id = elem_id + 1;
                    elements(elem_id, :) = [elem_id, 0, n0-1, n1-1, n2-1, n3-1, n4-1, n5-1, n6-1, n7-1];
                end
            end
        end
    end
    
    elements = elements(1:elem_id, :);
    materials = [1.0, 1.0, 0.0];
end

function [nodes, elements, materials] = generate_metamaterial_srr(params)
    fprintf('[MATLAB] Generating Split-Ring Resonator metamaterial...\n');
    
    period = getfield_default(params, 'period', 10e-3);
    srr_size = getfield_default(params, 'srr_size', 8e-3);
    srr_width = getfield_default(params, 'srr_width', 1e-3);
    srr_gap = getfield_default(params, 'srr_gap', 1e-3);
    substrate_thickness = getfield_default(params, 'substrate_thickness', 1.6e-3);
    resolution = getfield_default(params, 'resolution', 1e-3);
    
    nx = round(period / resolution) + 1;
    ny = nx;
    nz = round(substrate_thickness / resolution) + 1;
    
    total_nodes = nx * ny * nz;
    total_elems = (nx-1) * (ny-1) * (nz-1);
    nodes = zeros(total_nodes, 3);
    elements = zeros(total_elems, 9);
    
    node_id = 0;
    node_map = zeros(nx, ny, nz);
    
    for k = 1:nz
        for j = 1:ny
            for i = 1:nx
                x = (i - 1) * resolution - period/2;
                y = (j - 1) * resolution - period/2;
                z = (k - 1) * resolution;
                
                node_id = node_id + 1;
                node_map(i, j, k) = node_id;
                nodes(node_id, :) = [x, y, z];
            end
        end
    end
    
    materials = [
        1.0, 1.0, 0.0;
        4.4, 1.0, 0.02;
        1.0, 1.0, 1e6
    ];
    
    elem_id = 0;
    for k = 1:nz-1
        for j = 1:ny-1
            for i = 1:nx-1
                cx = ((i-0.5) * resolution) - period/2;
                cy = ((j-0.5) * resolution) - period/2;
                cz = ((k-0.5) * resolution);
                
                n0 = node_map(i, j, k) - 1;
                n1 = node_map(i+1, j, k) - 1;
                n2 = node_map(i, j+1, k) - 1;
                n3 = node_map(i+1, j+1, k) - 1;
                n4 = node_map(i, j, k+1) - 1;
                n5 = node_map(i+1, j, k+1) - 1;
                n6 = node_map(i, j+1, k+1) - 1;
                n7 = node_map(i+1, j+1, k+1) - 1;
                
                mat_id = 0;
                
                if cz > resolution * (nz-1) * 0.75 && cz < resolution * (nz-1) * 0.85
                    r = sqrt(cx^2 + cy^2);
                    if r > srr_size/2 - srr_width && r < srr_size/2
                        if abs(cy) > srr_gap/2 || cx < 0
                            mat_id = 2;
                        end
                    end
                end
                
                if cz > resolution * (nz-1) * 0.85
                    mat_id = 1;
                end
                
                elem_id = elem_id + 1;
                elements(elem_id, :) = [elem_id, mat_id, n0, n1, n2, n3, n4, n5, n6, n7];
            end
        end
    end
    
    elements = elements(1:elem_id, :);
end

function [nodes, elements, materials] = generate_photonic_crystal(params)
    fprintf('[MATLAB] Generating photonic crystal...\n');
    
    lattice_constant = getfield_default(params, 'lattice_constant', 5e-3);
    rod_radius = getfield_default(params, 'rod_radius', 1e-3);
    num_cells_x = getfield_default(params, 'num_cells_x', 5);
    num_cells_y = getfield_default(params, 'num_cells_y', 5);
    thickness = getfield_default(params, 'thickness', 2e-3);
    resolution = getfield_default(params, 'resolution', 0.5e-3);
    
    eps_rod = getfield_default(params, 'epsilon_r_rod', 12);
    eps_bg = getfield_default(params, 'epsilon_r_bg', 1);
    
    total_x = num_cells_x * lattice_constant;
    total_y = num_cells_y * lattice_constant;
    
    nx = round(total_x / resolution) + 1;
    ny = round(total_y / resolution) + 1;
    nz = round(thickness / resolution) + 1;
    
    total_nodes = nx * ny * nz;
    total_elems = (nx-1) * (ny-1) * (nz-1);
    nodes = zeros(total_nodes, 3);
    elements = zeros(total_elems, 9);
    
    node_id = 0;
    node_map = zeros(nx, ny, nz);
    
    for k = 1:nz
        for j = 1:ny
            for i = 1:nx
                x = (i - 1) * resolution;
                y = (j - 1) * resolution;
                z = (k - 1) * resolution;
                
                node_id = node_id + 1;
                node_map(i, j, k) = node_id;
                nodes(node_id, :) = [x, y, z];
            end
        end
    end
    
    materials = [
        eps_bg, 1.0, 0.0;
        eps_rod, 1.0, 0.0
    ];
    
    elem_id = 0;
    for k = 1:nz-1
        for j = 1:ny-1
            for i = 1:nx-1
                cx = (i - 0.5) * resolution;
                cy = (j - 0.5) * resolution;
                
                cell_x = floor(cx / lattice_constant);
                cell_y = floor(cy / lattice_constant);
                local_x = cx - cell_x * lattice_constant - lattice_constant/2;
                local_y = cy - cell_y * lattice_constant - lattice_constant/2;
                
                n0 = node_map(i, j, k) - 1;
                n1 = node_map(i+1, j, k) - 1;
                n2 = node_map(i, j+1, k) - 1;
                n3 = node_map(i+1, j+1, k) - 1;
                n4 = node_map(i, j, k+1) - 1;
                n5 = node_map(i+1, j, k+1) - 1;
                n6 = node_map(i, j+1, k+1) - 1;
                n7 = node_map(i+1, j+1, k+1) - 1;
                
                r = sqrt(local_x^2 + local_y^2);
                if r < rod_radius
                    mat_id = 1;
                else
                    mat_id = 0;
                end
                
                elem_id = elem_id + 1;
                elements(elem_id, :) = [elem_id, mat_id, n0, n1, n2, n3, n4, n5, n6, n7];
            end
        end
    end
    
    elements = elements(1:elem_id, :);
end

function [nodes, elements, materials] = load_custom_mesh(params)
    filename = getfield_default(params, 'filename', 'mesh.vtk');
    
    fprintf('[MATLAB] Loading custom mesh from %s...\n', filename);
    
    fid = fopen(filename, 'r');
    if fid == -1
        error('Cannot open file: %s', filename);
    end
    
    tline = fgetl(fid);
    while ~feof(fid)
        if contains(tline, 'POINTS')
            parts = strsplit(tline);
            num_nodes = str2double(parts{2});
            nodes = fscanf(fid, '%f %f %f', [3, num_nodes])';
        end
        
        if contains(tline, 'CELLS')
            parts = strsplit(tline);
            num_cells = str2double(parts{2});
            cell_data = fscanf(fid, '%d', [1, Inf]);
            
            elements = [];
            idx = 1;
            for e = 1:num_cells
                num_nodes = cell_data(idx);
                idx = idx + 1;
                node_ids = cell_data(idx:idx+num_nodes-1);
                idx = idx + num_nodes;
                elements = [elements; e, 0, node_ids];
            end
        end
        
        tline = fgetl(fid);
    end
    
    fclose(fid);
    
    materials = [1.0, 1.0, 0.0];
end

function mesh_data = export_to_json(nodes, elements, materials, params)
    fprintf('[MATLAB] Exporting mesh to JSON...\n');
    
    mesh_data = struct();
    mesh_data.nodes = num2cell(nodes, 2);
    mesh_data.materials = struct();
    mesh_data.materials.epsilon_r = materials(:, 1);
    mesh_data.materials.mu_r = materials(:, 2);
    mesh_data.materials.conductivity = materials(:, 3);
    
    elem_list = [];
    for e = 1:size(elements, 1)
        elem_list = [elem_list, struct(...
            'id', elements(e, 1), ...
            'material_id', elements(e, 2), ...
            'nodes', num2cell(elements(e, 3:end)) ...
        )];
    end
    mesh_data.elements = elem_list;
    
    if nargin > 3
        mesh_data.params = params;
    end
    
    if isfield(params, 'output_file')
        json_str = jsonencode(mesh_data);
        fid = fopen(params.output_file, 'w');
        fprintf(fid, '%s', json_str);
        fclose(fid);
        fprintf('[MATLAB] Mesh exported to %s\n', params.output_file);
    end
end

function val = getfield_default(s, field, default_val)
    if isfield(s, field)
        val = s.(field);
    else
        val = default_val;
    end
end

function test_srr_mesh()
    params = struct();
    params.period = 10e-3;
    params.srr_size = 8e-3;
    params.resolution = 1e-3;
    params.output_file = 'srr_mesh.json';
    
    [nodes, elements, materials] = generate_mesh('metamaterial_srr', params);
    
    figure;
    scatter3(nodes(:,1), nodes(:,2), nodes(:,3), 10, 'filled');
    xlabel('X (m)');
    ylabel('Y (m)');
    zlabel('Z (m)');
    title('SRR Metamaterial Mesh');
    axis equal;
    
    export_to_json(nodes, elements, materials, params);
end
